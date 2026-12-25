// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// Checks once that the server can be tested at all, then runs the tests.
// Without this a wrong password would be a hundred timeouts.
#include "live_cleanup.h"
#include "live_cloud_helpers.h"

#include <iostream>

static bool cloudAnswers() {
  const auto& s = LiveCloudSettings::get();
  if (s.host.empty() || s.upstream.empty() || s.downstream.empty()) {
    std::cerr << "QUARKDB_CLOUD_HOST, _UPSTREAM and _DOWNSTREAM must be set (use run_cloud_tests.sh)\n";
    return false;
  }
  WiFiClient socket;
  PubSubClient mqtt(socket);
  mqtt.setBufferSize(4096);
  if (!connectLive(mqtt)) {
    std::cerr << "Cannot connect to " << s.host << ":" << s.port << ": " << mqttStateName(mqtt.state());
    if (mqtt.state() == MQTT_CONNECT_FAILED) std::cerr << " (" << socket.error() << ")";
    std::cerr << "\n";
    return false;
  }
  bool answered = false;
  mqtt.setCallback([&](char*, uint8_t* payload, unsigned int length) {
    JsonDocument m;
    if (!deserializeJson(m, payload, length)) answered |= m["type"] == "status" && m["mid"] == 4242;
  });
  mqtt.subscribe(s.downstream.c_str());
  mqtt.publish(s.upstream.c_str(), R"({"__quarkdb__msg__":true,"type":"query","list":"qpreflight","inst":"","seq":0,"mid":4242})");
  unsigned long start = millis();
  while (!answered && mqtt.connected() && millis() - start < s.timeoutMs) mqtt.loop();
  if (answered) return true;
  if (!mqtt.connected()) {
    std::cerr << "The broker closed the connection after subscribe/publish: is this user allowed on the topics?\n";
  } else {
    std::cerr << "Connected, but no \"status\" came back within " << s.timeoutMs << " ms.\n"
              << "Check that the QuarkDB cloud service is running, listens on the upstream topic\n  " << s.upstream
              << "\nanswers on the downstream topic\n  " << s.downstream << "\nand that this user may use both.\n";
  }
  return false;
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  if (!GTEST_FLAG_GET(list_tests) && !cloudAnswers()) return 2;
  if (GTEST_FLAG_GET(list_tests)) return RUN_ALL_TESTS();
  LiveCleanup::dropLeftovers();
  const int result = RUN_ALL_TESTS();
  LiveCleanup::finish();
  return result;
}
