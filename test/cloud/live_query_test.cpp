// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// Query / status against the real cloud: who answers what, what the device
// sends in return, and what happens when a query or its answer is lost.
#include "live_cloud_helpers.h"

using LiveCloudQuery = LiveCloudTest;

TEST_F(LiveCloudQuery, QueryIsAnsweredWithItsMid) {
  String list = newList();
  createSynced(list);
  ASSERT_EQ(goOnline(), 1);
  ASSERT_TRUE(waitFor([&] { return !received("status", list).empty(); })) << "no status";
  JsonDocument query = sent("query", list).at(0);
  JsonDocument status = received("status", list).at(0);
  EXPECT_EQ(status["mid"].as<unsigned long>(), query["mid"].as<unsigned long>());
  EXPECT_EQ(status["inst"], "") << "the cloud never saw this list";
  std::string text;
  serializeJson(status, text);
  EXPECT_TRUE(db.isQuarkDBMessage(config.subscribeTopic.c_str(), String(text))) << "marker missing: " << text;
}

TEST_F(LiveCloudQuery, EveryListIsAnsweredForItself) {
  std::vector<String> lists;
  for (int i = 0; i < 4; i++) {
    lists.push_back(newList());
    createSynced(lists.back());
    if (i > 0) addMany(lists.back(), i);
  }
  sync(lists);
  for (auto& list : lists) expectCloudMatches(list);
  clearMessages();
  goOffline();
  sync(lists);
  for (size_t i = 0; i < lists.size(); i++) {
    ASSERT_EQ(received("status", lists[i]).size(), 1u);
    JsonDocument status = received("status", lists[i])[0];
    EXPECT_EQ(status["inst"].as<std::string>(), inst(lists[i]));
    EXPECT_EQ(status["seq"].as<long>(), static_cast<long>(i));
    EXPECT_EQ(status["mid"].as<unsigned long>(), sent("query", lists[i]).at(0)["mid"].as<unsigned long>());
  }
}

TEST_F(LiveCloudQuery, NothingIsSentWhenTheCloudIsUpToDate) {
  String list = newList();
  createSynced(list);
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  reboot();
  clearMessages();
  sync(list);
  quiet();
  ASSERT_EQ(transport.sent.size(), 2u);
  EXPECT_EQ(transport.sent[0]["type"], "query");
  EXPECT_EQ(transport.sent[1]["type"], "queryLists");
}

TEST_F(LiveCloudQuery, ChangesMadeBeforeTheAnswerWaitForIt) {
  String list = newList();
  createSynced(list);
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  goOffline();
  clearMessages();
  ASSERT_EQ(goOnline(), 1);
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  EXPECT_EQ(sentCount("op", list), 0u) << "pushed blindly";
  ASSERT_TRUE(waitForState(list, "insync"));
  EXPECT_EQ(sentCount("op", list), 1u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudQuery, LostQueryIsSentAgain) {
  config.queryTimeoutMs = 300;
  ASSERT_TRUE(enableSync());
  callReportStatus = true;
  String list = newList();
  createSynced(list);
  addThree(list);
  faultOnSend("query", LiveTransport::Lose);
  sync(list);
  EXPECT_GE(sentCount("query", list), 2u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudQuery, QueryThatCouldNotBePublishedIsSentAgain) {
  config.queryTimeoutMs = 300;
  ASSERT_TRUE(enableSync());
  callReportStatus = true;
  String list = newList();
  createSynced(list);
  addThree(list);
  faultOnSend("query", LiveTransport::Fail);
  EXPECT_EQ(goOnline(), 0);
  ASSERT_TRUE(waitForState(list, "insync"));
  expectCloudMatches(list);
}

TEST_F(LiveCloudQuery, LostStatusIsAskedForAgain) {
  config.queryTimeoutMs = 300;
  ASSERT_TRUE(enableSync());
  callReportStatus = true;
  String list = newList();
  createSynced(list);
  addThree(list);
  bool lost = false;
  onReceive("status", [&](const JsonDocument&, const std::string& text) {
    if (lost) return Strings{text};
    lost = true;
    return Strings{};
  });
  sync(list);
  EXPECT_TRUE(lost);
  EXPECT_GE(sentCount("query", list), 2u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudQuery, RepeatedStatusIsActedOnOnce) {
  String list = newList();
  createSynced(list);
  sync(list);
  expectCloudMatches(list);
  goOffline();
  addThree(list);
  clearMessages();
  onReceive("status", [](const JsonDocument&, const std::string& text) { return Strings{text, text}; });
  sync(list);
  quiet();
  EXPECT_EQ(sentCount("op", list), 3u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudQuery, LateStatusOfAnEarlierQueryIsIgnored) {
  String list = newList();
  createSynced(list);
  addThree(list);
  std::string first;
  onReceive("status", [&](const JsonDocument&, const std::string& text) {
    if (!first.empty()) return Strings{first, text};  // the old answer arrives just before the new one
    first = text;
    return Strings{text};
  });
  sync(list);
  expectCloudMatches(list);
  goOffline();
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  clearMessages();
  sync(list);
  quiet();
  EXPECT_EQ(sentCount("snapshot", list), 0u) << "the old status said the cloud has nothing";
  EXPECT_EQ(sentCount("op", list), 1u);
  expectCloudMatches(list);
}

// The device's flash went back in time (e.g. an old image was flashed)
TEST_F(LiveCloudQuery, CloudAheadOfTheDeviceIsRealigned) {
  String list = newList();
  createSynced(list);
  addThree(list);
  sync(list);
  std::vector<std::pair<std::string, std::string>> image;
  for (auto& path : SPIFFS.paths()) image.emplace_back(path, SPIFFS.readRaw(path));
  addMany(list, 3);
  expectCloudMatches(list);
  goOffline();
  SPIFFS.reset();
  for (auto& file : image) SPIFFS.writeRaw(file.first, file.second);
  reboot();
  clearMessages();
  sync(list);
  EXPECT_EQ(seq(list), 3);
  EXPECT_EQ(sentCount("snapshot", list), 1u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudQuery, DisabledSyncKeepsLoggingAndCatchesUp) {
  String list = newList();
  createSynced(list);
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  db.disableSync();
  clearMessages();
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  ASSERT_EQ(db.deleteRecords(list, R"({"name":"a"})"), 1);
  quiet();
  EXPECT_TRUE(transport.sent.empty());
  EXPECT_EQ(cloudStatus(list).seq, 3);
  ASSERT_TRUE(enableSync());
  sync(list);
  expectCloudMatches(list);
}

// dbStatus has no answer: the server has to take it and keep serving
TEST_F(LiveCloudQuery, StatusReportsAreAccepted) {
  std::vector<String> lists;
  for (int i = 0; i < 8; i++) {
    lists.push_back(newList());
    createSynced(lists.back());
  }
  sync(lists);
  ASSERT_TRUE(waitForCloudLists());  // no report before
  clearMessages();
  advanceMillis(31000);
  ASSERT_TRUE(db.reportStatus());
  auto reports = sent("dbStatus", "");
  ASSERT_GE(reports.size(), 2u) << "expected a chunked report";
  EXPECT_EQ(reports.back()["last"], true);
  quiet();
  ASSERT_TRUE(mqtt.connected()) << "the broker closed the connection";
  ASSERT_TRUE(add(lists[0], R"({"name":"after the report"})"));
  expectCloudMatches(lists[0]);
}
