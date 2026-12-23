// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// The oplog against the real cloud: every change the device logs has to give
// the same list in the cloud, whatever the link does to the messages.
#include "live_cloud_helpers.h"

#include <random>

using LiveCloudOplog = LiveCloudFormTest;
using LiveCloudOplogRules = LiveCloudTest;

// Every write path, through the API and the CLI: 8 oplog entries
static void writeEverything(QuarkDB& db, const String& list, const std::function<std::string(const std::string&)>& cli) {
  JsonDocument doc;
  deserializeJson(doc, R"([{"_ts":1000,"name":"a"},{"_ts":3000,"name":"c"},{"_ts":2000,"name":"b"}])");
  ASSERT_TRUE(db.addRecord(list, doc[0].as<JsonObject>()));
  doc.as<JsonArray>().remove(0);
  ASSERT_EQ(db.addRecords(list, doc.as<JsonArray>()), 2);
  deserializeJson(doc, R"({"name":"a1","v":1})");
  ASSERT_EQ(db.updateRecords(list, R"({"name":"a"})", doc.as<JsonObject>()), 1);
  ASSERT_EQ(db.deleteRecords(list, R"({"name":"b"})"), 1);
  const std::string prefix = "QUARKDB>db." + std::string(list.c_str());
  cli(prefix + R"(.add({"_ts":4000,"name":"d"}))");
  cli(prefix + R"(.update({ "filter" : {"name" : "d"} , "updateObj" : {"name" : "d1"} }))");
  cli(prefix + R"(.delete({"name":"c"}))");
}

TEST_P(LiveCloudOplog, OnlineChangesAreAppliedAndAcknowledged) {
  String list = newList();
  createSynced(list, GetParam());
  sync(list);
  clearMessages();
  writeEverything(db, list, [this](const std::string& line) { return cli(line); });
  ASSERT_EQ(seq(list), 8);
  auto ops = sent("op", list);
  ASSERT_EQ(ops.size(), 8u);
  expectCloudMatches(list);
  for (auto& op : ops) {
    EXPECT_TRUE(waitFor([&] {
      for (auto& ack : received("ack", list)) {
        if (ack["mid"].as<unsigned long>() == op["mid"].as<unsigned long>()) return true;
      }
      return false;
    })) << "no ack for op " << op["seq"].as<long>();
  }
  quiet();
  EXPECT_EQ(sentCount("op", list), 8u) << "acks never cause a resend";
}

TEST_P(LiveCloudOplog, OfflineChangesAreReplayedAfterAReboot) {
  String list = newList();
  createSynced(list, GetParam());
  sync(list);
  expectCloudMatches(list);
  goOffline();
  clearMessages();
  writeEverything(db, list, [this](const std::string& line) { return cli(line); });
  EXPECT_TRUE(transport.sent.empty());
  reboot();
  sync(list);
  EXPECT_EQ(sentCount("op", list), 8u);
  EXPECT_EQ(sentCount("snapshot", list), 0u);
  expectCloudMatches(list);
}

TEST_P(LiveCloudOplog, RolledOverOplogIsReplacedByASnapshot) {
  config.maxOplogBytes = 100;
  ASSERT_TRUE(enableSync());
  String list = newList();
  createSynced(list, GetParam());
  sync(list);
  expectCloudMatches(list);
  goOffline();
  clearMessages();
  writeEverything(db, list, [this](const std::string& line) { return cli(line); });
  sync(list);
  EXPECT_EQ(sentCount("op", list), 0u);
  EXPECT_GE(sentCount("snapshot", list), 1u);
  expectCloudMatches(list);
}

TEST_P(LiveCloudOplog, LostOpIsNoticedAndRequestedAgain) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  clearMessages();
  faultOnSend("op", LiveTransport::Lose);
  ASSERT_EQ(update(list, R"({"name":"a"})", R"({"name":"a1"})"), 1);  // never arrives
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  ASSERT_TRUE(waitFor([&] { return !received("request", list).empty(); })) << "the cloud did not ask for the missing op";
  EXPECT_EQ(received("request", list)[0]["from"].as<long>(), 4);
  expectCloudMatches(list);
}

TEST_P(LiveCloudOplog, LostLastOpIsSentAfterTheNextQuery) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  faultOnSend("op", LiveTransport::Lose);
  ASSERT_EQ(db.deleteRecords(list, R"({"name":"b"})"), 1);
  quiet();
  EXPECT_EQ(cloudStatus(list).seq, 3);
  goOffline();
  sync(list);
  expectCloudMatches(list);
}

TEST_P(LiveCloudOplog, FailedPublishGoesOutWithTheNextChange) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  faultOnSend("op", LiveTransport::Fail);
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  EXPECT_EQ(info(list)["pending"].as<int>(), 1);
  ASSERT_EQ(db.deleteRecords(list, R"({"name":"a"})"), 1);
  EXPECT_EQ(info(list)["pending"].as<int>(), 0);
  expectCloudMatches(list);
}

TEST_P(LiveCloudOplog, RepeatedOpIsAppliedOnce) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  transport.onSend = [&](const JsonDocument& m, std::string& text) {
    if (m["type"] == "op") mqtt.publish(config.publishTopic.c_str(), text.c_str());
    return LiveTransport::Deliver;
  };
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  ASSERT_EQ(update(list, R"({"name":"d"})", R"({"name":"d1"})"), 1);
  ASSERT_TRUE(add(list, R"({"_ts":5000,"name":"d"})"));
  expectCloudMatches(list);
}

// Random changes over a link that drops the connection and loses messages
TEST_P(LiveCloudOplog, RandomChangesOverABadLinkConverge) {
  const unsigned seed = std::random_device{}();
  SCOPED_TRACE("seed " + std::to_string(seed));
  std::mt19937 random(seed);
  auto pick = [&](int n) { return static_cast<int>(random() % n); };
  String list = newList();
  createSynced(list, GetParam());
  sync(list);
  transport.onSend = [&](const JsonDocument& m, std::string&) {
    int dice = pick(20);
    if (m["type"] != "op" || dice > 1) return LiveTransport::Deliver;
    return dice ? LiveTransport::Lose : LiveTransport::Fail;
  };
  for (int i = 1; i <= 80; i++) {
    std::string v = std::to_string(pick(20));
    std::string n = std::to_string(i);
    switch (pick(6)) {
      case 0: update(list, String("{\"v\":" + v + "}"), ("{\"v\":" + std::to_string(pick(20)) + ",\"changed\":" + n + "}").c_str()); break;
      case 1: db.deleteRecords(list, String("{\"v\":{\"$lt\":" + std::to_string(pick(5)) + "}}")); break;
      default: ASSERT_TRUE(add(list, ("{\"_ts\":" + std::to_string(1 + pick(100000)) + ",\"v\":" + v + ",\"n\":" + n + "}").c_str()));
    }
    if (pick(15) == 0) goOffline();
    else if (!mqtt.connected() && pick(4) == 0) goOnline();
    loopOnce();
    // Pace the changes to the server: wait until it has caught up now and then
    if (i % 10 == 0 && mqtt.connected()) {
      ASSERT_TRUE(cloudStatus(list).answered) << "the cloud stopped answering";
    }
  }
  transport.onSend = nullptr;
  goOffline();
  sync(list);
  expectCloudMatches(list);
}

QUARKDB_EVERY_FORM(LiveCloudOplog);

// ------------------------------------- rules the cloud has to share ----

TEST_F(LiveCloudOplogRules, WritesThatMatchNothingDoNotMoveTheCloud) {
  String list = newList();
  createSynced(list);
  addThree(list);
  sync(list);
  clearMessages();
  EXPECT_EQ(update(list, R"({"name":"nobody"})", R"({"name":"x"})"), 0);
  EXPECT_EQ(db.deleteRecords(list, R"({"name":"nobody"})"), 0);
  EXPECT_TRUE(transport.sent.empty());
  expectCloudMatches(list);
}

TEST_F(LiveCloudOplogRules, EntryTooLargeForTheOplogIsSentAsSnapshot) {
  config.maxOplogBytes = 200;
  ASSERT_TRUE(enableSync());
  String list = newList();
  createSynced(list);
  addThree(list);
  sync(list);
  clearMessages();
  ASSERT_TRUE(add(list, ("{\"name\":\"" + std::string(180, 'x') + "\"}").c_str()));
  EXPECT_EQ(sentCount("op", list), 0u);
  EXPECT_EQ(sentCount("snapshot", list), 1u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudOplogRules, TornOplogIsSentAsSnapshot) {
  String list = newList();
  createSynced(list);
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  goOffline();
  ASSERT_TRUE(add(list, R"({"name":"d"})"));
  ASSERT_TRUE(add(list, R"({"name":"e"})"));
  std::string path = "/__quarkdb__/" + list.str() + ".oplog";
  std::string log = SPIFFS.readRaw(path);
  size_t fourth = log.find("{\"seq\":4");
  ASSERT_NE(fourth, std::string::npos);
  log.erase(log.find('\n', fourth) - 8, 7);  // the end of entry 4 is gone
  SPIFFS.writeRaw(path, log);
  reboot();
  clearMessages();
  sync(list);
  EXPECT_EQ(sentCount("snapshot", list), 1u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudOplogRules, TimestampRecordsAreReplacedMovedAndKeptSorted) {
  String list = newList();
  createSynced(list, Form::Timestamp);
  sync(list);
  addThree(list);
  ASSERT_TRUE(add(list, R"({"name":"early","_ts":500})"));
  ASSERT_TRUE(add(list, R"({"_ts":2000,"name":"b replaced"})"));
  expectCloudMatches(list);
  ASSERT_EQ(update(list, R"({"name":"early"})", R"({"_ts":2500,"name":"moved"})"), 1);
  expectCloudMatches(list);
  ASSERT_EQ(update(list, R"({"name":"a"})", R"({"_ts":3000,"name":"a over c"})"), 1);
  expectCloudMatches(list);
  ASSERT_EQ(update(list, "{}", R"({"name":"all"})"), 3);  // every record keeps its own "_ts"
  expectCloudMatches(list);
  ASSERT_TRUE(add(list, R"({"_ts":1766400000123,"name":"epoch milliseconds"})"));
  expectCloudMatches(list);
  EXPECT_EQ(deviceDocs(list).size(), 4u);
}

// The comparison the suite rests on: content counts, spelling does not
TEST(LiveCloudCompare, JsonIsComparedByContent) {
  auto text = [](const char* json) {
    JsonDocument doc;
    EXPECT_FALSE(deserializeJson(doc, json)) << json;
    return sameJson(doc.as<JsonVariantConst>());
  };
  EXPECT_EQ(text(R"({"_ts":1,"o":{"a":1,"b":[1,{"x":1,"y":2}]}})"), text(R"({"o":{"b":[1,{"y":2,"x":1}],"a":1},"_ts":1})"));
  EXPECT_EQ(text(R"({"n":1.5e10})"), text(R"({"n":15000000000})"));
  const char* different[][2] = {{R"({"a":1})", R"({"a":2})"},       {R"({"a":1})", R"({"a":"1"})"},
                                {R"({"a":1})", R"({"a":1,"b":null})"}, {R"({"a":[1,2]})", R"({"a":[2,1]})"},
                                {R"({"a":{}})", R"({"a":[]})"},     {R"({"a":null})", R"({"a":false})"},
                                {R"({"a":21.5})", R"({"a":21})"},   {R"({"a":""})", R"({"a":null})"}};
  for (auto& pair : different) EXPECT_NE(text(pair[0]), text(pair[1])) << pair[0] << " " << pair[1];
}

TEST_F(LiveCloudOplogRules, ValuesSurviveUnchanged) {
  String list = newList();
  createSynced(list);
  sync(list);
  for (const char* doc : {
           R"({"name":"quote \" backslash \\ slash / tab \t newline \n"})",
           R"({"name":"héllo wörld — ಬೆಂಗಳೂರು 🚀"})",
           R"({"zeta":1,"alpha":2,"mid":{"z":[3,1,2],"a":null}})",
           R"({"neg":-12,"zero":0,"big":4294967296,"float":21.5,"small":0.001,"exp":1.5e10})",
           R"({"yes":true,"no":false,"none":null,"empty":"","list":[],"object":{}})",
           R"({"type":"op","list":"other","seq":99,"mid":1,"inst":"x"})"}) {
    ASSERT_TRUE(add(list, doc));
  }
  expectCloudMatches(list);  // as ops
  Strings before = deviceDocs(list);
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  ASSERT_TRUE(waitForState(list, "insync"));
  EXPECT_EQ(deviceDocs(list), before);
}

// The cloud applies selectors itself: they must match what the device matched
struct Selector {
  const char* name;
  const char* json;
};
class LiveCloudSelector : public LiveCloudTest, public ::testing::WithParamInterface<Selector> {};

TEST_P(LiveCloudSelector, MatchesTheSameRecordsAsTheDevice) {
  String updated = newList(), deleted = newList();
  for (auto& list : {updated, deleted}) {
    seedPeople(list);  // creates the list
    ASSERT_TRUE(db.enableListSync(list));
  }
  sync({updated, deleted});
  int matches = update(updated, GetParam().json, R"({"name":"changed","age":1})");
  EXPECT_GT(matches, 0) << "the selector should match something";
  EXPECT_LT(matches, 5) << "the selector should not match everything";
  EXPECT_EQ(db.deleteRecords(deleted, GetParam().json), matches);
  expectCloudMatches(updated);
  expectCloudMatches(deleted);
}

INSTANTIATE_TEST_SUITE_P(Selectors, LiveCloudSelector,
                         ::testing::Values(Selector{"String", R"({"name":"alice"})"},
                                           Selector{"Number", R"({"age":43})"},
                                           Selector{"Float", R"({"temp":25.8})"},
                                           Selector{"Bool", R"({"active":true})"},
                                           Selector{"Nested", R"({"address.city":"BLR"})"},
                                           Selector{"SeveralFields", R"({"active":true,"address.city":"DEL"})"},
                                           Selector{"Eq", R"({"age":{"$eq":36}})"},
                                           Selector{"Gt", R"({"age":{"$gt":36}})"},
                                           Selector{"Gte", R"({"age":{"$gte":36}})"},
                                           Selector{"Lt", R"({"age":{"$lt":36}})"},
                                           Selector{"Lte", R"({"age":{"$lte":36}})"},
                                           Selector{"Range", R"({"age":{"$gt":24,"$lt":43}})"},
                                           Selector{"NestedOperator", R"({"address.pin":{"$gt":400001}})"},
                                           Selector{"ArrayIndex", R"({"scores[0]":{"$gt":20}})"},
                                           Selector{"EleMatchString", R"({"tags":{"$eleMatch":{"$eq":"b"}}})"},
                                           Selector{"EleMatchNumber", R"({"scores":{"$eleMatch":{"$gt":40}}})"}),
                         [](const ::testing::TestParamInfo<Selector>& p) { return p.param.name; });
