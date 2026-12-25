// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// Fixture for the live cloud tests (run_cloud_tests.sh). The device is the
// library on the mocked SPIFFS/Serial/ESP; MQTT is the real PubSubClient on
// a real socket, and the cloud is the real server.
//
// Two things make that testable:
//  - the probe: raw "query" / "restore" messages with mids of their own, sent
//    next to the device's. Their answers never reach the device; they tell
//    what the cloud really stores (cloudStatus(), cloudCopy()).
//  - the link: onSend / onReceive can fail, lose, change, repeat or reorder
//    real messages on their way, so faults are tested without scripting the
//    cloud's side.
//
// Every test uses list names of its own and drops them from the cloud when
// it ends; no other list on the topics is touched. The device is only told
// about the test's own lists in "cloudLists": it would restore all others.
#ifndef QUARKDB_LIVE_CLOUD_HELPERS_H
#define QUARKDB_LIVE_CLOUD_HELPERS_H

#include "test_helpers.h"

#include <PubSubClient.h>
#include <QuarkMqttTransport.h>
#include <WiFiClient.h>
#include <utils/db_utils.h>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// Connection settings, from the environment run_cloud_tests.sh sets
struct LiveCloudSettings {
  std::string host, user, pass, upstream, downstream, clientId;
  uint16_t port = 1883;
  unsigned long timeoutMs = 10000;  // longest wait for an answer
  unsigned long quietMs = 500;      // how long "nothing happens" is watched
  size_t maxInboundBytes = 0;       // 0 = the library's default
  static const LiveCloudSettings& get();
};

// Connects with the given settings
bool connectLive(PubSubClient& mqtt);
// Readable form of PubSubClient::state()
std::string mqttStateName(int state);
// What went over the wire since the connection was opened, and whether the
// login and the topics in it are exactly the configured ones
std::string wireReport(const WiFiClient& socket);

using Strings = std::vector<std::string>;

// Text that is equal for equal JSON values: the order of the keys of an object
// and the way a number is written (1.5e10, 15000000000) make no difference
std::string sameJson(JsonVariantConst value);

enum class Form { Json, Compact, Timestamp, Cached };

inline std::string formName(const ::testing::TestParamInfo<Form>& p) {
  switch (p.param) {
    case Form::Json: return "Json";
    case Form::Compact: return "Compact";
    case Form::Timestamp: return "Timestamp";
    default: return "Cached";
  }
}

#define QUARKDB_EVERY_FORM(suite) \
  INSTANTIATE_TEST_SUITE_P(Forms, suite, ::testing::Values(Form::Json, Form::Compact, Form::Timestamp, Form::Cached), formName)

// QuarkMqttTransport plus a record of what was sent and a faulty link
class LiveTransport : public QuarkTransport {
 public:
  enum Fate {
    Deliver,
    Fail,  // publish() returns false, the device knows
    Lose   // publish() succeeds but the message never arrives
  };
  explicit LiveTransport(PubSubClient& client) : mqtt_(client) {}
  bool connected() override { return mqtt_.connected(); }
  bool subscribe(const char* topic) override { return mqtt_.subscribe(topic); }
  size_t maxPayloadSize(const char* topic) override { return mqtt_.maxPayloadSize(topic); }
  bool publish(const char* topic, const char* payload) override;

  // Decides about every message and may change its payload
  std::function<Fate(const JsonDocument& message, std::string& payload)> onSend;
  std::vector<JsonDocument> sent;  // everything the device believes it sent

 private:
  QuarkMqttTransport mqtt_;
};

class LiveCloudTest : public QuarkDBTest {
 protected:
  struct CloudStatus {
    bool answered = false;
    std::string inst;
    long seq = -1;
  };
  struct CloudCopy : CloudStatus {
    std::string error;  // why the copy is not a valid snapshot, "" if it is
    Strings docs;       // sameJson() text, in the cloud's order
  };

  void SetUp() override;
  void TearDown() override;

  // ---- device ----
  // A list name nobody else uses (at most 12 characters)
  String newList();
  void createList(const String& list, Form form);
  // createList + enableListSync
  void createSynced(const String& list, Form form = Form::Json, QuarkRestoreMode restore = QUARK_RESTORE_INHERIT);
  // Records a (_ts 1000), b (2000), c (3000)
  void addThree(const String& list);
  // count records with "_ts" and "v" from first on, about 60 bytes each
  void addMany(const String& list, int count, int first = 1);
  bool enableSync() { return db.enableSync(&transport, config); }
  // Connects and runs the reconnect hook, like the sketch does
  int goOnline();
  void goOffline() { mqtt.disconnect(); }
  // RAM is lost and the connection too, flash is kept
  void reboot();
  // Online, and every list settled with the cloud
  void sync(const std::vector<String>& lists);
  void sync(const String& list) { sync(std::vector<String>{list}); }
  JsonDocument info(const String& list);
  std::string state(const String& list) { return info(list)["state"].as<std::string>(); }
  std::string inst(const String& list) { return info(list)["inst"].as<std::string>(); }
  long seq(const String& list) { return info(list)["seq"].as<long>(); }
  // The list's records as compact JSON, in order
  Strings deviceDocs(const String& list);
  // The records as stored, with the "_idx" the cloud must hold too
  Strings deviceRows(const String& list);
  std::string cli(const std::string& line);

  // ---- time ----
  // Runs the sketch's loop() for a while / until a condition holds
  void loopOnce();
  void pump(unsigned long ms);
  void quiet() { pump(LiveCloudSettings::get().quietMs); }
  bool waitFor(const std::function<bool()>& condition);
  bool waitForState(const String& list, const std::string& wanted);
  // The whole answer to "queryLists" arrived
  bool waitForCloudLists();

  // ---- messages ----
  std::vector<JsonDocument> sent(const std::string& type, const String& list);
  std::vector<JsonDocument> received(const std::string& type, const String& list);
  size_t sentCount(const std::string& type, const String& list) { return sent(type, list).size(); }
  void clearMessages() { transport.sent.clear(); inbound.clear(); }
  // onSend that gives the n-th message (0-based) of a type this fate, once
  void faultOnSend(const std::string& type, LiveTransport::Fate fate, int n = 0);
  // Replaces a message from the cloud by the returned ones (called for one type)
  void onReceive(const std::string& type, std::function<Strings(const JsonDocument&, const std::string&)> hook);

  // ---- what the cloud holds ----
  CloudStatus cloudStatus(const String& list);
  CloudCopy cloudCopy(const String& list);
  // The cloud ends up with exactly the device's instance, seq and records
  void expectCloudMatches(const String& list);
  void expectCloudHasNoCopy(const String& list);

  WiFiClient socket;
  PubSubClient mqtt{socket};
  LiveTransport transport{mqtt};
  QuarkSyncConfig config;
  bool callReportStatus = false;  // loop() also calls reportStatus()
  std::vector<JsonDocument> inbound;  // cloud -> device, as sent by the cloud

 private:
  void onMessage(char* topic, uint8_t* payload, unsigned int length);
  unsigned long probe(const char* type, const String& list, const std::string& inst, long seq, const char* extra = "");
  bool waitForProbe(unsigned long mid, size_t have);

  std::vector<String> lists_;
  std::set<unsigned long> probeMids_;
  std::map<unsigned long, Strings> probeInbox_;  // answers by probe mid
  std::string hookType_;
  std::function<Strings(const JsonDocument&, const std::string&)> hook_;
  unsigned long waitMs_ = 0;
};

// The same test for every list form
class LiveCloudFormTest : public LiveCloudTest, public ::testing::WithParamInterface<Form> {};

#endif
