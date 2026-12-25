// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

#include "live_cleanup.h"

#include "live_cloud_helpers.h"

#include <chrono>
#include <deque>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

using SteadyClock = std::chrono::steady_clock;

namespace {

// Notes of this run: "<host> <topic>", then "+name" / "-name" lines. The file
// stays locked while the run is alive, so a parallel run leaves it alone.
struct Notes {
  std::set<std::string> lists;
  std::filesystem::path path;
  int fd = -1;

  void write(const std::string& line) {
    if (fd >= 0 && ::write(fd, line.data(), line.size()) != static_cast<ssize_t>(line.size())) {
      std::cerr << "Cannot write " << path << ", lists of a stopped run will not be cleaned up\n";
    }
  }
};

std::filesystem::path notesDir() {
  const char* dir = getenv("QUARKDB_CLOUD_NOTES_DIR");
  return dir && *dir ? dir : "/build/cloud-lists";
}

std::string target() {
  const auto& s = LiveCloudSettings::get();
  return s.host + ":" + std::to_string(s.port) + " " + s.upstream;
}

Notes& notes() {
  static Notes n = [] {
    Notes fresh;
    std::error_code error;
    std::filesystem::create_directories(notesDir(), error);
    std::string name = (notesDir() / "run-XXXXXX").string();
    fresh.fd = mkostemp(&name[0], O_APPEND | O_CLOEXEC);
    fresh.path = name;
    if (fresh.fd >= 0) flock(fresh.fd, LOCK_EX | LOCK_NB);
    fresh.write(target() + "\n");
    return fresh;
  }();
  return n;
}

void print(const char* what, const std::set<std::string>& lists) {
  std::cout << what;
  for (auto& list : lists) std::cout << " " << list;
  std::cout << std::endl;
}

}  // namespace

void LiveCleanup::noteList(const std::string& list) {
  notes().lists.insert(list);
  notes().write("+" + list + "\n");
}

bool LiveCleanup::dropLists(PubSubClient& mqtt, std::set<std::string>& lists, unsigned long patienceMs) {
  const auto& s = LiveCloudSettings::get();
  const auto patience = std::chrono::milliseconds(patienceMs);
  const auto resend = std::chrono::milliseconds(std::max(patienceMs / 3, 1000UL));
  struct Asked { std::string list; SteadyClock::time_point at; };
  struct Held { std::string list, inst; long seq; };
  static unsigned long mid = 1000000000UL + (static_cast<unsigned long>(getpid()) * 7919UL + SteadyClock::now().time_since_epoch().count() / 1000) % 1000000000UL;
  std::map<unsigned long, Asked> open;
  std::deque<Held> held;
  auto lastAnswer = SteadyClock::now();

  mqtt.setCallback([&](char*, uint8_t* payload, unsigned int length) {
    JsonDocument m;
    if (deserializeJson(m, payload, length) || m["type"] != "status") return;
    auto asked = open.find(m["mid"].as<unsigned long>());
    if (asked == open.end()) return;
    lastAnswer = SteadyClock::now();
    const std::string list = asked->second.list, inst = m["inst"] | "";
    open.erase(asked);
    if (inst.empty()) {
      if (lists.erase(list) && notes().lists.erase(list)) notes().write("-" + list + "\n");
    } else {
      held.push_back({list, inst, m["seq"] | 0L});
    }
  });
  auto send = [&](const char* type, const std::string& list, const std::string& inst, long seq, const char* extra) {
    const std::string text = std::string("{\"__quarkdb__msg__\":true,\"type\":\"") + type + "\",\"list\":\"" + list + "\",\"inst\":\"" + inst +
                             "\",\"mid\":" + std::to_string(++mid) + ",\"seq\":" + std::to_string(seq) + extra + "}";
    return mqtt.publish(s.upstream.c_str(), text.c_str());
  };
  auto ask = [&](const std::string& list) {
    if (send("query", list, "", 0, "")) open[mid] = {list, SteadyClock::now()};
  };

  bool fresh = true;  // (re)connected or first round: nothing asked is still valid
  while (!lists.empty() && SteadyClock::now() - lastAnswer < patience) {
    if (!mqtt.connected()) {
      fresh = true;
      if (!connectLive(mqtt)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        continue;
      }
    }
    if (fresh) {
      fresh = false;
      open.clear();
      held.clear();
      if (!mqtt.subscribe(s.downstream.c_str())) continue;
    }
    // The server works in order: the question after the drop tells whether it worked
    while (!held.empty()) {
      Held h = held.front();
      held.pop_front();
      send("op", h.list, h.inst, h.seq + 1, ",\"op\":\"drop\"");
      ask(h.list);
    }
    std::set<std::string> asked;
    for (auto it = open.begin(); it != open.end();) {
      if (SteadyClock::now() - it->second.at > resend) {
        it = open.erase(it);
      } else {
        asked.insert(it->second.list);
        ++it;
      }
    }
    for (auto& list : lists) {
      if (asked.size() >= 8) break;  // a few at a time, the server is not made for bursts
      if (asked.insert(list).second) ask(list);
    }
    mqtt.loop();
  }
  mqtt.setCallback(nullptr);
  return lists.empty();
}

void LiveCleanup::dropLeftovers() {
  notes();
  std::error_code error;
  for (auto& entry : std::filesystem::directory_iterator(notesDir(), error)) {
    if (entry.path() == notes().path) continue;
    int fd = open(entry.path().c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) continue;
    // Locked: that run is still going on
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
      std::ifstream in(entry.path());
      std::string line;
      std::set<std::string> lists;
      if (std::getline(in, line) && line == target()) {
        while (std::getline(in, line)) {
          if (line.size() < 2) continue;
          if (line[0] == '+') lists.insert(line.substr(1));
          else lists.erase(line.substr(1));
        }
        if (!lists.empty()) print("Dropping lists an earlier run left in the cloud:", lists);
        WiFiClient socket;
        PubSubClient mqtt(socket);
        mqtt.setBufferSize(4096);
        if (dropLists(mqtt, lists, LiveCloudSettings::get().timeoutMs)) std::filesystem::remove(entry.path(), error);
        else print("Still in the cloud, tried again by the next run:", lists);
        mqtt.disconnect();
      }
    }
    close(fd);
  }
}

bool LiveCleanup::finish() {
  std::set<std::string> lists = notes().lists;
  if (!lists.empty()) {
    WiFiClient socket;
    PubSubClient mqtt(socket);
    mqtt.setBufferSize(4096);
    dropLists(mqtt, lists, std::max(LiveCloudSettings::get().timeoutMs, 30000UL));
    mqtt.disconnect();
  }
  if (lists.empty()) {
    std::error_code error;
    std::filesystem::remove(notes().path, error);
    std::cout << "Cleanup: every list of this run was dropped from the cloud\n";
    return true;
  }
  print("Cleanup: still in the cloud, dropped when the next run starts:", lists);
  return false;
}
