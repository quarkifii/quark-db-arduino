// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

#include "live_cloud_helpers.h"

#include "live_cleanup.h"

#include "reader/list_reader.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <random>

using Clock = std::chrono::steady_clock;

static std::mt19937& rng() {
  static std::mt19937 engine{std::random_device{}()};
  return engine;
}

static std::string base36(unsigned long value, int digits) {
  std::string out;
  for (int i = 0; i < digits; i++, value /= 36) out.insert(out.begin(), "0123456789abcdefghijklmnopqrstuvwxyz"[value % 36]);
  return out;
}

std::string sameJson(JsonVariantConst value) {
  std::string out;
  if (value.is<JsonObjectConst>()) {
    Strings members;
    for (JsonPairConst member : value.as<JsonObjectConst>()) {
      JsonDocument key;
      key.set(member.key().c_str());
      members.push_back(sameJson(key.as<JsonVariantConst>()) + ":" + sameJson(member.value()));
    }
    std::sort(members.begin(), members.end());
    for (auto& member : members) out += (out.empty() ? "" : ",") + member;
    return "{" + out + "}";
  }
  if (value.is<JsonArrayConst>()) {
    for (JsonVariantConst item : value.as<JsonArrayConst>()) out += (out.empty() ? "" : ",") + sameJson(item);
    return "[" + out + "]";
  }
  if (value.is<double>() && !value.is<long long>()) {
    // From the text: ArduinoJson may hold the number as a 32 bit float
    serializeJson(value, out);
    const double number = std::strtod(out.c_str(), nullptr);
    if (std::fabs(number) < 9007199254740992.0 && number == std::floor(number)) {
      return std::to_string(static_cast<long long>(number));
    }
    return out;
  }
  serializeJson(value, out);
  return out;
}

const LiveCloudSettings& LiveCloudSettings::get() {
  static const LiveCloudSettings settings = [] {
    auto env = [](const char* name) { const char* v = getenv(name); return std::string(v ? v : ""); };
    LiveCloudSettings s;
    s.host = env("QUARKDB_CLOUD_HOST");
    s.user = env("QUARKDB_CLOUD_USER");
    s.pass = env("QUARKDB_CLOUD_PASS");
    s.upstream = env("QUARKDB_CLOUD_UPSTREAM");
    s.downstream = env("QUARKDB_CLOUD_DOWNSTREAM");
    s.clientId = env("QUARKDB_CLOUD_CLIENT_ID");
    if (s.clientId.empty()) s.clientId = "quarkdb-test-" + base36(rng()(), 6);
    if (int port = atoi(env("QUARKDB_CLOUD_PORT").c_str())) s.port = static_cast<uint16_t>(port);
    if (long ms = atol(env("QUARKDB_CLOUD_TIMEOUT_MS").c_str())) s.timeoutMs = static_cast<unsigned long>(ms);
    if (long ms = atol(env("QUARKDB_CLOUD_QUIET_MS").c_str())) s.quietMs = static_cast<unsigned long>(ms);
    if (long n = atol(env("QUARKDB_CLOUD_MAX_INBOUND").c_str())) s.maxInboundBytes = static_cast<size_t>(n);
    return s;
  }();
  return settings;
}

bool connectLive(PubSubClient& mqtt) {
  const auto& s = LiveCloudSettings::get();
  mqtt.setServer(s.host.c_str(), s.port);
  mqtt.setKeepAlive(60);
  return s.user.empty() ? mqtt.connect(s.clientId.c_str())
                        : mqtt.connect(s.clientId.c_str(), s.user.c_str(), s.pass.c_str());
}

std::string mqttStateName(int state) {
  switch (state) {
    case MQTT_CONNECTION_TIMEOUT: return "the broker did not answer the MQTT CONNECT";
    case MQTT_CONNECTION_LOST: return "connection lost";
    case MQTT_CONNECT_FAILED: return "TCP connection failed";
    case MQTT_DISCONNECTED: return "disconnected";
    case MQTT_CONNECTED: return "connected";
    case MQTT_CONNECT_BAD_PROTOCOL: return "protocol version refused";
    case MQTT_CONNECT_BAD_CLIENT_ID: return "client id refused";
    case MQTT_CONNECT_UNAVAILABLE: return "broker unavailable";
    case MQTT_CONNECT_BAD_CREDENTIALS: return "bad username or password";
    case MQTT_CONNECT_UNAUTHORIZED: return "not authorized";
    default: return "state " + std::to_string(state);
  }
}

// Splits raw MQTT bytes into packets: first byte and body. A cut last packet is left out.
static std::vector<std::pair<uint8_t, std::string>> mqttPackets(const std::string& bytes) {
  std::vector<std::pair<uint8_t, std::string>> out;
  for (size_t at = 0; at < bytes.size();) {
    const uint8_t first = static_cast<uint8_t>(bytes[at++]);
    size_t length = 0, shift = 0;
    uint8_t digit = 0x80;
    while ((digit & 0x80) && at < bytes.size() && shift < 28) {
      digit = static_cast<uint8_t>(bytes[at++]);
      length |= static_cast<size_t>(digit & 0x7F) << shift;
      shift += 7;
    }
    if ((digit & 0x80) || length > bytes.size() - at) break;
    out.emplace_back(first, bytes.substr(at, length));
    at += length;
  }
  return out;
}

std::string wireReport(const WiFiClient& socket) {
  const auto& s = LiveCloudSettings::get();
  // A length prefixed MQTT string
  auto text = [](const std::string& body, size_t& at) {
    if (at + 2 > body.size()) return std::string("<missing>");
    size_t n = static_cast<uint8_t>(body[at]) * 256u + static_cast<uint8_t>(body[at + 1]);
    std::string out = body.substr(at + 2, n);
    at += 2 + n;
    return out;
  };
  auto check = [](const char* what, const std::string& is, const std::string& wanted, bool secret = false) {
    return std::string(" ") + what + (is == wanted ? " correct" : secret ? " WRONG" : " WRONG \"" + is + "\"");
  };
  std::string out = "\n  sent:";
  for (auto& packet : mqttPackets(socket.sentBytes())) {
    const std::string& body = packet.second;
    switch (packet.first >> 4) {
      case 1: {
        size_t at = 10;  // protocol name, level, flags, keep alive
        out += " CONNECT[id " + text(body, at);
        if (!s.user.empty()) {
          out += check(", user", text(body, at), s.user);
          out += check(", password", text(body, at), s.pass, true);
        }
        out += "]";
        break;
      }
      case 8: { size_t at = 2; out += " SUBSCRIBE[" + check("topic", text(body, at), s.downstream).substr(1) + "]"; break; }
      case 3: { size_t at = 0; out += " PUBLISH[" + check("topic", text(body, at), s.upstream).substr(1) + "]"; break; }
      case 12: out += " PING"; break;
      case 14: out += " DISCONNECT"; break;
      default: out += " packet type " + std::to_string(packet.first >> 4);
    }
  }
  out += "\n  received:";
  for (auto& packet : mqttPackets(socket.receivedBytes())) {
    const std::string& body = packet.second;
    const std::string code = body.empty() ? "?" : std::to_string(static_cast<uint8_t>(body.back()));
    switch (packet.first >> 4) {
      case 2: out += " CONNACK=" + code; break;
      case 9: out += " SUBACK=" + code; break;
      case 3: out += " PUBLISH"; break;
      case 13: out += " PONG"; break;
      default: out += " packet type " + std::to_string(packet.first >> 4);
    }
  }
  return out + "\n";
}

// ---------------------------------------------------------- transport ----

bool LiveTransport::publish(const char* topic, const char* payload) {
  JsonDocument message;
  if (deserializeJson(message, payload)) ADD_FAILURE() << "the device published invalid JSON: " << payload;
  std::string text = payload;
  Fate fate = onSend ? onSend(message, text) : Deliver;
  if (fate == Fail) return false;
  if (fate == Deliver && !mqtt_.publish(topic, text.c_str())) return false;
  sent.push_back(message);
  return true;
}

// ------------------------------------------------------------ fixture ----

void LiveCloudTest::SetUp() {
  QuarkDBTest::SetUp();
  const auto& s = LiveCloudSettings::get();
  waitMs_ = s.timeoutMs;
  config.publishTopic = s.upstream.c_str();
  config.subscribeTopic = s.downstream.c_str();
  if (s.maxInboundBytes) config.maxInboundBytes = s.maxInboundBytes;
  // Larger than any message, so an oversized one is seen and reported
  // instead of being dropped inside PubSubClient
  ASSERT_TRUE(mqtt.setBufferSize(16384));
  mqtt.setCallback([this](char* topic, uint8_t* payload, unsigned int length) { onMessage(topic, payload, length); });
  ASSERT_TRUE(enableSync());
}

void LiveCloudTest::TearDown() {
  transport.onSend = nullptr;
  hook_ = nullptr;
  callReportStatus = false;
  if (HasFailure()) {
    std::cout << "---- device log ----\n" << Serial.output() << "--------------------\n";
  }
  // Until the cloud confirms it; what fails here is tried again at the end
  std::set<std::string> lists;
  for (auto& list : lists_) lists.insert(list.str());
  LiveCleanup::dropLists(mqtt, lists, waitMs_);
  mqtt.disconnect();
}

String LiveCloudTest::newList() {
  static const std::string run = "q" + base36(rng()(), 6);
  static unsigned long counter = 0;
  lists_.push_back(String(run + base36(counter++, 3)));
  LiveCleanup::noteList(lists_.back().str());  // before the cloud can know it
  return lists_.back();
}

void LiveCloudTest::createList(const String& list, Form form) {
  switch (form) {
    case Form::Json: ASSERT_TRUE(db.createList(list)); break;
    case Form::Compact: ASSERT_TRUE(db.createList(list, true)); break;
    case Form::Timestamp: ASSERT_TRUE(db.createTimedList(list)); break;
    case Form::Cached:
      ASSERT_TRUE(db.createList(list));
      ASSERT_TRUE(db.enableCachedList(list));
      break;
  }
}

void LiveCloudTest::createSynced(const String& list, Form form, QuarkRestoreMode restore) {
  ASSERT_NO_FATAL_FAILURE(createList(list, form));
  QuarkListSyncOptions options;
  options.restore = restore;
  ASSERT_TRUE(db.enableListSync(list, options));
}

void LiveCloudTest::addThree(const String& list) {
  ASSERT_TRUE(add(list, R"({"_ts":1000,"name":"a"})"));
  ASSERT_TRUE(add(list, R"({"_ts":2000,"name":"b"})"));
  ASSERT_TRUE(add(list, R"({"_ts":3000,"name":"c"})"));
}

void LiveCloudTest::addMany(const String& list, int count, int first) {
  for (int i = first; i < first + count; i++) {
    std::string n = std::to_string(i);
    std::string doc = "{\"_ts\":" + std::to_string(100000 + i) + ",\"v\":" + n + ",\"name\":\"record number " + n + " of the list\"}";
    ASSERT_TRUE(add(list, doc.c_str()));
  }
}

int LiveCloudTest::goOnline() {
  if (!mqtt.connected() && !connectLive(mqtt)) {
    ADD_FAILURE() << "MQTT connection failed: " << mqttStateName(mqtt.state()) << " " << socket.error();
    return -1;
  }
  return db.syncCloud();
}

void LiveCloudTest::reboot() {
  goOffline();
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  ASSERT_TRUE(enableSync());
}

void LiveCloudTest::sync(const std::vector<String>& lists) {
  ASSERT_GE(goOnline(), static_cast<int>(lists.size()));
  for (auto& list : lists) {
    ASSERT_TRUE(waitForState(list, "insync")) << list.c_str() << " is " << state(list) << ": the cloud did not answer the query (" << socket.link() << ")" << wireReport(socket);
  }
}

JsonDocument LiveCloudTest::info(const String& list) {
  JsonDocument doc;
  if (!db.getSyncInfo(list, &doc)) ADD_FAILURE() << "no sync info for " << list.c_str();
  return doc;
}

Strings LiveCloudTest::deviceDocs(const String& list) {
  JsonDocument records;
  db.getRecords(list, "{}", &records);
  Strings docs;
  for (JsonVariant record : records.as<JsonArray>()) {
    docs.push_back(sameJson(record));
  }
  return docs;
}

Strings LiveCloudTest::deviceRows(const String& list) {
  Strings rows;
  DBUtils utils;
  DBListReader reader;
  if (!reader.open(utils.getListFileName(list), 4096)) {
    ADD_FAILURE() << "cannot read " << list.c_str();
    return rows;
  }
  JsonDocument record;
  int status;
  while ((status = reader.next(&record, nullptr)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_OK) rows.push_back(sameJson(record.as<JsonVariantConst>()));
  }
  reader.close();
  return rows;
}

std::string LiveCloudTest::cli(const std::string& line) {
  size_t before = Serial.output().size();
  Serial.feed(line + "\n");
  db.processSerialCommand();
  return Serial.output().substr(before);
}

// --------------------------------------------------------------- time ----

void LiveCloudTest::loopOnce() {
  mqtt.loop();
  if (callReportStatus) db.reportStatus();
}

// Real time: tests may move the mock clock
void LiveCloudTest::pump(unsigned long ms) {
  auto end = Clock::now() + std::chrono::milliseconds(ms);
  do loopOnce(); while (Clock::now() < end);
}

bool LiveCloudTest::waitFor(const std::function<bool()>& condition) {
  auto end = Clock::now() + std::chrono::milliseconds(waitMs_);
  while (!condition()) {
    if (Clock::now() >= end) return false;
    loopOnce();
  }
  return true;
}

bool LiveCloudTest::waitForState(const String& list, const std::string& wanted) {
  return waitFor([&] { return state(list) == wanted; });
}

bool LiveCloudTest::waitForCloudLists() {
  const bool answered = waitFor([&] {
    auto chunks = received("cloudLists", "");
    return !chunks.empty() && chunks.back()["last"].as<bool>();
  });
  EXPECT_TRUE(answered) << "the cloud did not answer \"queryLists\" with \"cloudLists\"";
  return answered;
}

// ----------------------------------------------------------- messages ----

static std::vector<JsonDocument> select(const std::vector<JsonDocument>& all, const std::string& type, const String& list) {
  std::vector<JsonDocument> out;
  for (auto& m : all) {
    if (m["type"] == type && (list.isEmpty() || m["list"] == list.str())) out.push_back(m);
  }
  return out;
}

std::vector<JsonDocument> LiveCloudTest::sent(const std::string& type, const String& list) { return select(transport.sent, type, list); }
std::vector<JsonDocument> LiveCloudTest::received(const std::string& type, const String& list) { return select(inbound, type, list); }

void LiveCloudTest::faultOnSend(const std::string& type, LiveTransport::Fate fate, int n) {
  transport.onSend = [type, fate, n](const JsonDocument& m, std::string&) mutable {
    return m["type"] == type && n-- == 0 ? fate : LiveTransport::Deliver;
  };
}

void LiveCloudTest::onReceive(const std::string& type, std::function<Strings(const JsonDocument&, const std::string&)> hook) {
  hookType_ = type;
  hook_ = hook;
}

void LiveCloudTest::onMessage(char* topic, uint8_t* payload, unsigned int length) {
  std::string text(reinterpret_cast<char*>(payload), length);
  JsonDocument message;
  if (deserializeJson(message, text)) {
    ADD_FAILURE() << "the cloud sent invalid JSON: " << text;
    return;
  }
  unsigned long mid = message["mid"].as<unsigned long>();
  if (probeMids_.count(mid)) {
    probeInbox_[mid].push_back(text);
    return;
  }
  // Another list's traffic (a device or test run on the same topics)
  auto mine = [&](const std::string& name) {
    return std::any_of(lists_.begin(), lists_.end(), [&](const String& l) { return l.str() == name; });
  };
  std::string name = message["list"] | "";
  if (!name.empty() && !mine(name)) return;
  if (message["type"] == "cloudLists") {
    JsonArray lists = message["lists"].as<JsonArray>();
    for (size_t i = lists.size(); i-- > 0;) {
      if (!mine(lists[i]["list"] | "")) lists.remove(i);
    }
    inbound.push_back(message);
    std::string own;
    serializeJson(message, own);
    db.handleMessage(topic, String(own));
    return;
  }
  inbound.push_back(message);
  if (!hook_ || message["type"] != hookType_) {
    // Straight from the client's buffer, as in a sketch
    db.handleMessage(topic, payload, length);
    return;
  }
  for (auto& out : hook_(message, text)) db.handleMessage(topic, String(out));
}

// -------------------------------------------------------------- probe ----

unsigned long LiveCloudTest::probe(const char* type, const String& list, const std::string& inst, long seq, const char* extra) {
  static unsigned long mid = rng()() & 0x7FFFFFFFUL;
  mid++;
  probeMids_.insert(mid);
  std::string message = std::string("{\"__quarkdb__msg__\":true,\"type\":\"") + type + "\",\"list\":\"" + list.c_str() + "\",\"inst\":\"" + inst +
                        "\",\"mid\":" + std::to_string(mid) + (db.isTimestampList(list) ? ",\"ts\":true" : "") +
                        ",\"seq\":" + std::to_string(seq) + extra + "}";
  if (!mqtt.publish(config.publishTopic.c_str(), message.c_str())) ADD_FAILURE() << "could not publish " << message << " (" << socket.link() << ")" << wireReport(socket);
  return mid;
}

// True once more than `have` answers to the probe arrived. Answers to other
// probes (e.g. the ack of a dropped list) may come in between.
bool LiveCloudTest::waitForProbe(unsigned long mid, size_t have) {
  return waitFor([&] { return probeInbox_[mid].size() > have; });
}

LiveCloudTest::CloudStatus LiveCloudTest::cloudStatus(const String& list) {
  CloudStatus out;
  JsonDocument local;
  bool synced = db.getSyncInfo(list, &local);
  unsigned long mid = probe("query", list, synced ? local["inst"].as<std::string>() : "", synced ? local["seq"].as<long>() : 0);
  if (!waitForProbe(mid, 0)) return out;
  JsonDocument status;
  deserializeJson(status, probeInbox_[mid][0]);
  if (status["type"] != "status") {
    ADD_FAILURE() << "expected a status, got " << probeInbox_[mid][0];
    return out;
  }
  out.answered = true;
  out.inst = status["inst"] | "";
  out.seq = status["seq"] | 0L;
  return out;
}

LiveCloudTest::CloudCopy LiveCloudTest::cloudCopy(const String& list) {
  CloudCopy copy;
  static_cast<CloudStatus&>(copy) = cloudStatus(list);
  if (!copy.answered) {
    copy.error = "the cloud did not answer a query";
    return copy;
  }
  if (copy.inst.empty()) return copy;
  unsigned long mid = probe("restore", list, copy.inst, copy.seq);
  unsigned long crc = 0;
  for (size_t i = 0;; i++) {
    if (!waitForProbe(mid, i)) {
      copy.error = "chunk " + std::to_string(i) + " of the restore never came";
      return copy;
    }
    JsonDocument chunk;
    deserializeJson(chunk, probeInbox_[mid][i]);
    if (chunk["type"] != "snapshot") copy.error = "a restore was answered with " + probeInbox_[mid][i];
    else if (!chunk["i"].is<long>() || chunk["i"].as<size_t>() != i) copy.error = "chunk out of order: " + probeInbox_[mid][i];
    else if (i == 0 && (chunk["inst"] | "") != copy.inst) copy.error = "the snapshot has another inst than the status";
    else if (probeInbox_[mid][i].size() > config.maxInboundBytes) copy.error = "a chunk of " + std::to_string(probeInbox_[mid][i].size()) + " bytes exceeds maxInboundBytes, a device drops it";
    if (!copy.error.empty()) return copy;
    if (chunk["seq"].is<long>()) copy.seq = chunk["seq"].as<long>();
    for (JsonVariant doc : chunk["docs"].as<JsonArray>()) {
      copy.docs.push_back(sameJson(doc));
      std::string line;  // the checksum is over the text as sent
      serializeJson(doc, line);
      line += "\n";
      crc = DBUtils::crc32(crc, line.c_str(), line.size());
    }
    if (chunk["last"] == true) {
      if (chunk["count"] != copy.docs.size()) copy.error = "\"count\" is not the number of documents sent";
      else if (chunk["crc"].as<unsigned long>() != crc) copy.error = "\"crc\" does not match the documents sent";
      return copy;
    }
  }
}

void LiveCloudTest::expectCloudMatches(const String& list) {
  CloudCopy cloud;
  auto same = [&] {
    cloud = cloudCopy(list);
    return cloud.error.empty() && cloud.inst == inst(list) && cloud.seq == seq(list) && cloud.docs == deviceRows(list);
  };
  // The server may apply messages asynchronously: ask until it has caught up
  auto end = Clock::now() + std::chrono::milliseconds(waitMs_);
  // At the device's position nothing is left to apply: once the same wrong
  // copy has been seen for a while, waiting longer cannot make it right
  const auto settleTime = std::chrono::milliseconds(2000);
  auto settledSince = Clock::now();
  Strings seen;
  bool settling = false;
  while (!same()) {
    bool atPosition = cloud.error.empty() && cloud.inst == inst(list) && cloud.seq == seq(list);
    if (!atPosition || !settling || cloud.docs != seen) settledSince = Clock::now();
    settling = atPosition;
    seen = cloud.docs;
    if (Clock::now() >= end || (settling && Clock::now() - settledSince >= settleTime)) {
      if (!cloud.error.empty()) {
        ADD_FAILURE() << list.c_str() << ": " << cloud.error;
        return;
      }
      EXPECT_EQ(cloud.inst, inst(list)) << "the cloud holds another instance of " << list.c_str();
      EXPECT_EQ(cloud.seq, seq(list)) << "the cloud is not at the device's position, " << list.c_str();
      EXPECT_EQ(cloud.docs, deviceRows(list)) << "cloud copy (left) and device (right) differ, " << list.c_str();
      return;
    }
    pump(100);
  }
}

void LiveCloudTest::expectCloudHasNoCopy(const String& list) {
  CloudStatus cloud;
  auto end = Clock::now() + std::chrono::milliseconds(waitMs_);
  do {
    cloud = cloudStatus(list);
    if (cloud.answered && cloud.inst.empty()) return;
    pump(100);
  } while (Clock::now() < end);
  EXPECT_TRUE(cloud.answered) << "the cloud did not answer a query";
  EXPECT_EQ(cloud.inst, "") << "the cloud still holds " << list.c_str();
}
