// The MIT License (MIT)
//
// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

// "queryLists": the device asks after a boot which lists the cloud holds and
// restores the ones only the cloud has, except those deleted or switched off here.
#include "cloud_test_helpers.h"

class CloudQueryListsTest : public CloudSyncTest {
 protected:
  // The reconnect hook without the fixture's automatic answer
  int connectRaw() {
    clearPublished();
    EXPECT_TRUE(mqtt.connect("esp-1"));
    return db.syncCloud();
  }
  size_t count(const std::string& wanted) {
    size_t n = 0;
    for (auto& t : types()) n += t == wanted;
    return n;
  }
  unsigned long listsMid() {
    unsigned long found = 0;
    for (size_t i = 0; i < publishedCount(); i++) {
      if (type(i) == "queryLists") found = mid(i);
    }
    EXPECT_NE(found, 0u) << "queryLists was not sent";
    return found;
  }
  static std::string entry(const std::string& list, const std::string& inst = "c1", long seq = 5, const std::string& listType = "jsonl") {
    return "{\"list\":\"" + list + "\",\"inst\":\"" + inst + "\",\"seq\":" + std::to_string(seq) + ",\"listType\":\"" + listType + "\"}";
  }
  bool cloudHolds(const std::string& entries) { return cloudSends(cloudListsJson(listsMid(), "[" + entries + "]")); }
  std::string copy(const std::string& list, const std::string& listType = "jsonl", const std::string& inst = "c1", long seq = 5) {
    std::string json = snapshotJson(list, inst, seq, 0, true, R"([{"_ts":1000,"name":"a","_idx":1},{"_ts":2000,"name":"b","_idx":2}])");
    return json.insert(1, "\"listType\":\"" + listType + "\",");
  }
  void expectRestored(const std::string& list) {
    EXPECT_EQ(findNames(list.c_str(), "{}"), (Names{"a", "b"}));
    EXPECT_TRUE(db.isListSyncEnabled(list.c_str()));
    EXPECT_EQ(inst(list.c_str()), "c1");
    EXPECT_EQ(seq(list.c_str()), 5);
    EXPECT_EQ(state(list.c_str()), "insync");
  }
  void wipe() {
    mqtt.disconnect();
    SPIFFS.reset();
    ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
    ASSERT_TRUE(enableSync());
  }
};

TEST_F(CloudQueryListsTest, AskedOncePerBootAfterTheListQueries) {
  seedSynced("cfg");
  EXPECT_EQ(connectRaw(), 1) << "only lists are counted";
  EXPECT_EQ(types(), (std::vector<std::string>{"query", "queryLists"}));
  JsonDocument asked = message(1);
  EXPECT_TRUE(asked["__quarkdb__msg__"].as<bool>());
  EXPECT_EQ(asked.size(), 3u);
  EXPECT_TRUE(cloudHolds(entry("cfg", inst("cfg"), 3)));
  mqtt.disconnect();
  connectRaw();
  EXPECT_EQ(count("queryLists"), 0u) << "answered already";
  mqtt.disconnect();
  reboot();
  connectRaw();
  EXPECT_EQ(count("queryLists"), 1u);
}

TEST_F(CloudQueryListsTest, WipedDeviceGetsEveryListInItsOwnForm) {
  config.restoreOnMismatch = false;  // makes no difference: nothing local to lose
  ASSERT_TRUE(enableSync());
  EXPECT_EQ(connectRaw(), 0);
  EXPECT_EQ(types(), (std::vector<std::string>{"queryLists"}));
  EXPECT_TRUE(cloudHolds(entry("plain") + "," + entry("small", "c1", 5, "compact") + "," + entry("series", "c1", 5, "timestamp") + "," +
                         entry("fast", "c1", 5, "cached")));
  EXPECT_EQ(count("restore"), 4u);
  for (size_t i = 1; i < 5; i++) {
    JsonDocument request = message(i);
    EXPECT_EQ(request["inst"].as<std::string>(), "c1");
    EXPECT_EQ(request["seq"].as<long>(), 5);
    EXPECT_EQ(request["ts"].as<bool>(), request["list"] == "series");
  }
  EXPECT_EQ(state("plain"), "restoring");
  EXPECT_FALSE(db.isListSyncEnabled("plain"));
  EXPECT_FALSE(SPIFFS.exists(syncPath("plain").c_str())) << "nothing on flash before the copy is complete";
  EXPECT_TRUE(cloudSends(copy("series", "timestamp")));
  EXPECT_TRUE(cloudSends(copy("plain")));
  EXPECT_TRUE(cloudSends(copy("fast", "cached")));
  EXPECT_TRUE(cloudSends(copy("small", "compact")));
  for (const char* list : {"plain", "small", "series", "fast"}) {
    SCOPED_TRACE(list);
    expectRestored(list);
  }
  EXPECT_TRUE(db.isTimestampList("series"));
  EXPECT_FALSE(db.isTimestampList("plain"));
  EXPECT_TRUE(db.isCachedListEnabled("fast"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("small")).substr(0, 6), compactHeader());
  // they sync on, by the ids of the cloud's records, also after a reboot
  mqtt.disconnect();
  reboot();
  EXPECT_EQ(connectAndSync(), 4);
  EXPECT_TRUE(cloudSends(statusJson("plain", "c1", 5)));
  clearPublished();
  ASSERT_EQ(db.deleteRecords("plain", R"({"name":"b"})"), 1);
  ASSERT_EQ(types(), (std::vector<std::string>{"op"}));
  EXPECT_EQ(message(0)["seq"].as<long>(), 6);
  EXPECT_EQ(message(0)["sel"]["_idx"]["$in"][0].as<long>(), 2);
}

// The sketch usually creates its lists before the connection is up
TEST_F(CloudQueryListsTest, ListCreatedBeforeTheAnswerIsSettledByItsQuery) {
  for (bool restore : {true, false}) {
    SCOPED_TRACE(restore);
    config.restoreOnMismatch = restore;
    wipe();
    ASSERT_TRUE(db.createList("cfg"));
    ASSERT_TRUE(db.enableListSync("cfg"));
    EXPECT_EQ(connectRaw(), 1);
    unsigned long lists = listsMid();
    EXPECT_TRUE(cloudSends(statusJson("cfg", "c1", 5)));
    EXPECT_TRUE(cloudSends(cloudListsJson(lists, "[" + entry("cfg") + "," + entry("other") + "]")));
    EXPECT_EQ(count("snapshot"), restore ? 0u : 1u);
    EXPECT_EQ(count("restore"), restore ? 2u : 1u) << "one per list, never two for the same";
    EXPECT_TRUE(cloudSends(copy("other")));
    expectRestored("other");
    if (restore) {
      EXPECT_TRUE(cloudSends(copy("cfg")));
      expectRestored("cfg");
    }
  }
}

TEST_F(CloudQueryListsTest, DeletedListIsDroppedInTheCloudAndNotRestored) {
  seedSynced("cfg");
  const std::string id = inst("cfg");
  ASSERT_TRUE(db.deleteList("cfg"));
  reboot();
  EXPECT_EQ(connectRaw(), 1);
  unsigned long lists = listsMid();
  EXPECT_TRUE(cloudSends(statusJson("cfg", id, 3)));
  EXPECT_TRUE(cloudSends(cloudListsJson(lists, "[" + entry("cfg", id, 3) + "]")));
  EXPECT_EQ(count("restore"), 0u);
  ASSERT_EQ(count("op"), 1u);
  EXPECT_EQ(message(2)["op"], "drop");
  EXPECT_EQ(message(2)["inst"].as<std::string>(), id);
  EXPECT_LT(db.getRecordCount("cfg"), 0);
}

// The marker is for the deleted copy, not for the name
TEST_F(CloudQueryListsTest, NewerListUnderADeletedNameIsRestored) {
  seedSynced("cfg");
  ASSERT_TRUE(db.deleteList("cfg"));
  connectRaw();
  unsigned long lists = listsMid();
  EXPECT_TRUE(cloudSends(statusJson("cfg", "c1", 5)));
  EXPECT_EQ(count("op"), 0u) << "not the copy that was deleted";
  EXPECT_TRUE(cloudSends(cloudListsJson(lists, "[" + entry("cfg") + "]")));
  EXPECT_TRUE(cloudSends(copy("cfg")));
  expectRestored("cfg");
}

TEST_F(CloudQueryListsTest, ListSwitchedOffHereIsLeftAloneInTheCloud) {
  seedSynced("cfg");
  ASSERT_TRUE(db.disableListSync("cfg"));
  EXPECT_FALSE(db.disableListSync("cfg")) << "not synced any more";
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  EXPECT_EQ(types(), (std::vector<std::string>{"queryLists"})) << "exists, not synced";
  ASSERT_TRUE(db.deleteList("cfg"));
  mqtt.disconnect();
  reboot();
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  EXPECT_EQ(types(), (std::vector<std::string>{"queryLists"})) << "deleted, neither restored nor dropped";
  // switched on again it is an ordinary list
  ASSERT_TRUE(db.createList("cfg"));
  ASSERT_TRUE(db.enableListSync("cfg"));
  EXPECT_FALSE(SPIFFS.exists("/__quarkdb__/cfg.off"));
}

TEST_F(CloudQueryListsTest, ListThatWasNeverSyncedIsLeftAlone) {
  ASSERT_TRUE(db.createList("cfg"));
  ASSERT_TRUE(add("cfg", R"({"name":"local"})"));
  ASSERT_TRUE(enableSync());
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  EXPECT_EQ(types(), (std::vector<std::string>{"queryLists"}));
  EXPECT_EQ(findNames("cfg", "{}"), (Names{"local"}));
}

// Only the file of a synced list is gone: restored without createList()
TEST_F(CloudQueryListsTest, LostFileIsRestoredWhateverTheFlagSays) {
  config.restoreOnMismatch = false;
  seedSynced("cfg");
  const std::string id = inst("cfg");
  SPIFFS.remove(listPath("cfg").c_str());
  reboot();
  connectAndSync();
  clearPublished();
  EXPECT_TRUE(cloudSends(statusJson("cfg", id, 3)));
  EXPECT_EQ(types(), (std::vector<std::string>{"restore"}));
  EXPECT_TRUE(cloudSends(copy("cfg", "jsonl", id, 3)));
  EXPECT_EQ(findNames("cfg", "{}"), (Names{"a", "b"}));
}

TEST_F(CloudQueryListsTest, ListCreatedWhileItIsRestoredIsKept) {
  ASSERT_TRUE(enableSync());
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  ASSERT_TRUE(db.createList("cfg"));
  ASSERT_TRUE(add("cfg", R"({"name":"mine"})"));
  EXPECT_FALSE(cloudSends(copy("cfg")));
  EXPECT_EQ(findNames("cfg", "{}"), (Names{"mine"}));
  EXPECT_FALSE(db.isListSyncEnabled("cfg"));
  EXPECT_FALSE(SPIFFS.exists(restorePath("cfg").c_str()));
}

TEST_F(CloudQueryListsTest, InterruptedRestoreStartsOverOnTheNextConnection) {
  ASSERT_TRUE(enableSync());
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg") + "," + entry("done")));
  EXPECT_TRUE(cloudSends(copy("done")));
  EXPECT_TRUE(cloudSends(snapshotJson("cfg", "c1", 5, 0, false, R"([{"name":"a"}])")));
  mqtt.disconnect();
  for (bool rebooted : {false, true}) {
    SCOPED_TRACE(rebooted);
    if (rebooted) reboot();
    EXPECT_EQ(connectRaw(), 1) << "only the list that is complete";
    EXPECT_TRUE(cloudHolds(entry("cfg") + "," + entry("done")));
    EXPECT_EQ(count("restore"), 1u);
    mqtt.disconnect();
  }
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  EXPECT_TRUE(cloudSends(copy("cfg")));
  expectRestored("cfg");
}

TEST_F(CloudQueryListsTest, RefusedCopyLeavesNothingBehindAndIsNotRetriedInALoop) {
  ASSERT_TRUE(enableSync());
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  clearPublished();
  EXPECT_FALSE(cloudSends(snapshotJson("cfg", "c1", 5, 0, true, R"([{"name":"a"}])", 1)));  // wrong crc
  EXPECT_TRUE(SPIFFS.paths().empty());
  advanceMillis(31000);
  db.reportStatus();
  EXPECT_EQ(count("restore") + count("queryLists"), 0u);
  EXPECT_LT(db.getRecordCount("cfg"), 0);
}

// Any reset between the first chunk and the end leaves a list that is
// restored on the next boot: never half a list, never one that is not synced
TEST_F(CloudQueryListsTest, PowerLossAtAnyPointEndsWithTheWholeList) {
  int point = 0;
  for (bool cut = true; cut; point++) {
    SCOPED_TRACE(point);
    ASSERT_LT(point, 2000);
    wipe();
    connectRaw();
    EXPECT_TRUE(cloudHolds(entry("cfg", "c1", 5, "timestamp")));
    const std::string snapshot = copy("cfg", "timestamp");
    SPIFFS.powerLossAfter(point);
    cloudSends(snapshot);
    cut = SPIFFS.poweredOff();
    mqtt.disconnect();
    reboot();
    if (cut) {
      connectRaw();
      unsigned long lists = listsMid();
      if (count("query") == 1) {
        cloudSends(statusJson("cfg", "c1", 5));
      }
      EXPECT_TRUE(cloudSends(cloudListsJson(lists, "[" + entry("cfg", "c1", 5, "timestamp") + "]")));
      if (count("restore") == 1) {
        EXPECT_TRUE(cloudSends(copy("cfg", "timestamp")));
      }
      expectRestored("cfg");
    }
    EXPECT_EQ(findNames("cfg", "{}"), (Names{"a", "b"}));
    EXPECT_TRUE(db.isListSyncEnabled("cfg"));
    EXPECT_TRUE(db.isTimestampList("cfg"));
  }
  EXPECT_GT(point, 3);
}

TEST_F(CloudQueryListsTest, LimitsAreRespected) {
  db.setMaxListCount(3);
  ASSERT_TRUE(db.createList("mine"));
  ASSERT_TRUE(enableSync());
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("a1") + "," + entry("a2") + "," + entry("a3")));
  EXPECT_EQ(count("restore"), 2u);
  // and the number of lists that can be synced
  db.setMaxListCount(50);
  wipe();
  connectRaw();
  std::string many;
  for (int i = 0; i < __QUARKDB_MAX_SYNC_LISTS__ + 3; i++) many += (i ? "," : "") + entry("l" + std::to_string(i));
  config.maxInboundBytes = 4096;
  ASSERT_TRUE(enableSync());
  EXPECT_TRUE(cloudHolds(many));
  EXPECT_EQ(count("restore"), (size_t)__QUARKDB_MAX_SYNC_LISTS__);
}

TEST_F(CloudQueryListsTest, AnswerInChunksAndInvalidEntries) {
  ASSERT_TRUE(enableSync());
  connectRaw();
  const unsigned long mid = listsMid();
  EXPECT_FALSE(cloudSends(cloudListsJson(mid + 1, "[" + entry("x") + "]"))) << "another question";
  EXPECT_FALSE(cloudSends(cloudListsJson(mid, "[" + entry("x") + "]", 1, true))) << "chunk 0 is missing";
  EXPECT_FALSE(cloudSends(cloudListsJson(mid, "7")));
  EXPECT_EQ(count("restore"), 0u);
  EXPECT_TRUE(cloudSends(cloudListsJson(mid, "[" + entry("a") + ",5,{},{\"list\":\"noinst\"}," + entry("bad/name") + "]", 0, false)));
  EXPECT_TRUE(cloudSends(cloudListsJson(mid, "[" + entry("b") + "]", 1, true)));
  EXPECT_EQ(count("restore"), 2u);
  EXPECT_FALSE(cloudSends(cloudListsJson(mid, "[" + entry("c") + "]"))) << "answered already";
  EXPECT_EQ(count("restore"), 2u);
}

TEST_F(CloudQueryListsTest, UnansweredQuestionIsRepeatedAFewTimesOnly) {
  ASSERT_TRUE(enableSync());
  connectRaw();
  for (int i = 0; i < 200; i++) {
    advanceMillis(10000);
    db.reportStatus();
  }
  EXPECT_EQ(count("queryLists"), 1u + __QUARKDB_SYNC_QUERY_BACKOFF_MAX__);
  mqtt.disconnect();
  connectRaw();
  EXPECT_EQ(count("queryLists"), 1u) << "asked again on the next connection";
  EXPECT_TRUE(cloudHolds(""));
}

// A report in between would describe a wiped device as an empty one
TEST_F(CloudQueryListsTest, NoDbStatusUntilEveryListIsRestored) {
  ASSERT_TRUE(enableSync());
  connectRaw();
  advanceMillis(31000);  // the periodic report is due
  EXPECT_FALSE(db.reportStatus());
  EXPECT_EQ(count("queryLists"), 2u) << "the question is still repeated";
  EXPECT_TRUE(cloudHolds(entry("a1") + "," + entry("a2", "c1", 5, "timestamp")));
  EXPECT_FALSE(db.reportStatus());
  EXPECT_TRUE(cloudSends(copy("a1")));
  EXPECT_FALSE(db.reportStatus()) << "a2 is still missing";
  EXPECT_EQ(count("dbStatus"), 0u);
  EXPECT_TRUE(cloudSends(copy("a2", "timestamp")));
  EXPECT_TRUE(db.reportStatus()) << "overdue, sent right away";
  JsonDocument report = message(publishedCount() - 1);
  ASSERT_EQ(report["listConfig"].size(), 2u);
  for (JsonVariant list : report["listConfig"].as<JsonArray>()) {
    EXPECT_EQ(list["state"].as<int>(), 2);
    EXPECT_EQ(list["type"], list["listName"] == "a2" ? "timestamp" : "jsonl");
  }
}

TEST_F(CloudQueryListsTest, GetReportIsAnsweredOnceTheListsAreRestored) {
  const std::string getReport = R"({"type":"getReport"})";
  ASSERT_TRUE(enableSync());
  connectRaw();
  EXPECT_TRUE(cloudSends(getReport));
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  EXPECT_TRUE(cloudSends(getReport));
  EXPECT_EQ(count("dbStatus"), 0u);
  EXPECT_TRUE(cloudSends(copy("cfg")));
  EXPECT_EQ(count("dbStatus"), 1u) << "once, without reportStatus()";
  EXPECT_TRUE(cloudSends(getReport));
  EXPECT_EQ(count("dbStatus"), 2u) << "from now on right away";
  // nothing to restore: with the answer
  mqtt.disconnect();
  reboot();
  connectRaw();
  EXPECT_TRUE(cloudSends(getReport));
  EXPECT_EQ(count("dbStatus"), 0u);
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  EXPECT_EQ(count("dbStatus"), 1u);
}

TEST_F(CloudQueryListsTest, DbStatusIsNotHeldForEver) {
  for (unsigned long queryTimeout : {30000UL, 0UL}) {
    SCOPED_TRACE(queryTimeout);
    config.queryTimeoutMs = queryTimeout;
    wipe();
    connectRaw();  // a cloud that does not know "queryLists"
    int seconds = 0;
    while (!db.reportStatus() && seconds < 1000) {
      advanceMillis(1000);
      seconds++;
    }
    EXPECT_EQ(seconds, queryTimeout ? 240 : 30);
    EXPECT_EQ(count("queryLists"), queryTimeout ? 1u + __QUARKDB_SYNC_QUERY_BACKOFF_MAX__ : 1u);
  }
  // a restore that never arrives, and one that is refused
  config.queryTimeoutMs = 30000;
  wipe();
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  advanceMillis(59000);
  EXPECT_FALSE(db.reportStatus());
  advanceMillis(1000);
  EXPECT_TRUE(db.reportStatus());
  wipe();
  connectRaw();
  EXPECT_TRUE(cloudHolds(entry("cfg")));
  EXPECT_FALSE(cloudSends(snapshotJson("cfg", "c1", 5, 0, true, R"([{"name":"a"}])", 1)));
  EXPECT_TRUE(cloudSends(R"({"type":"getReport"})"));
  EXPECT_EQ(count("dbStatus"), 1u);
}

TEST_F(CloudQueryListsTest, OtherTopicsAreAskedAgain) {
  ASSERT_TRUE(enableSync());
  connectRaw();
  EXPECT_TRUE(cloudHolds(""));
  ASSERT_TRUE(enableSync());
  db.syncCloud();
  EXPECT_EQ(count("queryLists"), 1u) << "same topics";
  config.publishTopic = "devices/esp-2/quarkdb/out";
  ASSERT_TRUE(enableSync());
  db.syncCloud();
  EXPECT_EQ(count("queryLists"), 2u);
}

TEST_F(CloudQueryListsTest, CloudNegativeSeqDoesNotLoopSnapshotAndQuery) {
  ASSERT_TRUE(enableSync());
  EXPECT_EQ(connectRaw(), 0);
  EXPECT_TRUE(cloudHolds(entry("cfg", "c1", -1)));
  ASSERT_EQ(types(), (std::vector<std::string>{"queryLists", "restore"}));
  EXPECT_EQ(message(1)["seq"].as<long>(), 0);

  clearPublished();
  std::string snap = snapshotJson("cfg", "c1", -1, 0, true, "[]");
  snap.insert(1, "\"listType\":\"jsonl\",");
  EXPECT_TRUE(cloudSends(snap));
  ASSERT_EQ(types(), (std::vector<std::string>{"query"}));
  EXPECT_EQ(seq("cfg"), 0);
  EXPECT_EQ(message(0)["seq"].as<long>(), 0);

  clearPublished();
  EXPECT_TRUE(cloudSends(statusJson("cfg", "c1", -1)));
  ASSERT_EQ(types(), (std::vector<std::string>{"snapshot"}));
  EXPECT_EQ(message(0)["seq"].as<long>(), 0);
  EXPECT_EQ(state("cfg"), "insync");
  EXPECT_EQ(cloudSeq("cfg"), 0);
  EXPECT_EQ(seq("cfg"), 0);

  // Subsequent reportStatus() ticks must not re-query or re-send the snapshot
  clearPublished();
  for (int i = 0; i < 5; i++) {
    advanceMillis(1000);
    db.reportStatus();
  }
  EXPECT_EQ(publishedCount(), 0u);
}
