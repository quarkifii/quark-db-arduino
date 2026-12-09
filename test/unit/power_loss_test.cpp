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

// Power-loss safety: update/delete write the new list to ".tmp", rename it to
// ".new" once complete, remove ".jsonl" and rename ".new" into its place.
// recoverList() discards ".tmp" (always incomplete) and installs ".new"
// (always complete) on the next access, whatever state the remove left.
#include "test_helpers.h"

class PowerLossTest : public QuarkDBTest {
 protected:
  // Simulates a reboot: power back on and the DB initialised again.
  void reboot() {
    SPIFFS.powerOn();
    ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  }
  const Names everyone{"alice", "bob", "carol", "dave", "erin"};
};

TEST_F(PowerLossTest, UpdateWritesThroughTempFileAndCleansUp) {
  seedPeople();
  ASSERT_EQ(update("people", R"({"name":"alice"})", R"({"name":"ann"})"), 1);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann", "bob", "carol", "dave", "erin"}));
}

TEST_F(PowerLossTest, PowerLossBeforeRemovingListRollsForward) {
  seedPeople();
  SPIFFS.powerLossOnRemove(/*partial=*/false);
  update("people", R"({"name":"alice"})", R"({"name":"ann"})");
  ASSERT_TRUE(SPIFFS.exists(newPath("people").c_str()));
  reboot();
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann", "bob", "carol", "dave", "erin"}));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

// The case a plain "keep .jsonl if it exists" rule gets wrong: power is cut
// halfway through removing the list file, which survives half-erased.
TEST_F(PowerLossTest, PowerLossWhileRemovingListInstallsCompleteNewFile) {
  seedPeople();
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  update("people", R"({"name":"alice"})", R"({"name":"ann"})");
  ASSERT_TRUE(SPIFFS.exists(listPath("people").c_str()));  // half-erased
  reboot();
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann", "bob", "carol", "dave", "erin"}));
  EXPECT_EQ(db.getRecordCount("people"), 5);
}

TEST_F(PowerLossTest, PowerLossWhileRemovingListDuringDeleteRecords) {
  seedPeople();
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  db.deleteRecords("people", R"({"active":true})");
  reboot();
  EXPECT_EQ(findNames("people", "{}"), (Names{"bob", "dave"}));
}

TEST_F(PowerLossTest, PowerLossDuringRecoveryIsRecoveredNextTime) {
  seedPeople();
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  update("people", R"({"name":"alice"})", R"({"name":"ann"})");
  SPIFFS.powerOn();
  SPIFFS.powerLossOnRemove(/*partial=*/true);  // cut again during recovery
  db.getRecordCount("people");
  reboot();
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann", "bob", "carol", "dave", "erin"}));
}

TEST_F(PowerLossTest, PowerLossWhileWritingTempFileDuringUpdateKeepsOriginal) {
  seedPeople();
  SPIFFS.powerLossAfterOpen("w");
  update("people", R"({"name":"alice"})", R"({"name":"ann"})");
  reboot();
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));  // partial temp discarded
}

TEST_F(PowerLossTest, PowerLossWhileWritingTempFileDuringDeleteKeepsOriginal) {
  seedPeople();
  SPIFFS.powerLossAfterOpen("w");
  db.deleteRecords("people", R"({"name":"alice"})");
  reboot();
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_EQ(findNames("people", "{}"), everyone);
}

TEST_F(PowerLossTest, PartialTempFileNextToListIsDiscarded) {
  seedPeople();
  std::string original = SPIFFS.readRaw(listPath("people"));
  SPIFFS.writeRaw(tmpPath("people"), "{\"name\":\"half");
  reboot();
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), original);
}

TEST_F(PowerLossTest, NewFileIsInstalledWhenListFileIsGone) {
  // State after power loss between removing the list file and the rename.
  SPIFFS.writeRaw(newPath("people"), "{\"name\":\"ann\"}\r\n{\"name\":\"bob\"}\r\n");
  reboot();
  EXPECT_EQ(db.getRecordCount("people"), 2);
  EXPECT_TRUE(SPIFFS.exists(listPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann", "bob"}));
}

TEST_F(PowerLossTest, LoneTempFileIsDiscarded) {
  SPIFFS.writeRaw(tmpPath("people"), "{\"name\":\"ann\"}\r\n");
  reboot();
  EXPECT_EQ(db.getRecordCount("people"), -1);
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(PowerLossTest, EveryOperationRecoversAnInterruptedSwap) {
  const std::string content = "{\"name\":\"ann\"}\r\n";
  auto interrupted = [&] {
    SPIFFS.reset();
    SPIFFS.writeRaw(newPath("people"), content);
  };

  interrupted();
  JsonDocument result;
  EXPECT_EQ(db.getRecords("people", "{}", &result), 1);

  interrupted();
  EXPECT_TRUE(add("people", R"({"name":"bob"})"));
  EXPECT_EQ(db.getRecordCount("people"), 2);

  interrupted();
  EXPECT_EQ(update("people", "{}", R"({"name":"x"})"), 1);

  interrupted();
  EXPECT_EQ(db.deleteRecords("people", "{}"), 1);

  interrupted();
  EXPECT_FALSE(db.createList("people"));  // recovered, so it already exists

  interrupted();
  EXPECT_TRUE(db.deleteList("people"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(PowerLossTest, InterruptedListStillShowsInShowLists) {
  SPIFFS.writeRaw(newPath("people"), "{\"name\":\"ann\"}\r\n");
  SPIFFS.writeRaw(tmpPath("other"), "{\"name\":\"half");
  Serial.reset();
  Serial.feed("QUARKDB>show lists\n");
  db.processSerialCommand();
  EXPECT_NE(Serial.output().find("Lists found are..\npeople"), std::string::npos) << Serial.output();
  EXPECT_EQ(Serial.output().find("other"), std::string::npos) << Serial.output();
}

TEST_F(PowerLossTest, DeleteListRemovesLeftoverRewriteFiles) {
  seedPeople();
  SPIFFS.writeRaw(tmpPath("people"), "junk");
  SPIFFS.writeRaw(newPath("people"), "{\"name\":\"zed\"}\r\n");
  EXPECT_TRUE(db.deleteList("people"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(PowerLossTest, FailedTempWriteLeavesListUntouched) {
  seedPeople();
  std::string original = SPIFFS.readRaw(listPath("people"));
  SPIFFS.failOpen("w");
  EXPECT_EQ(update("people", "{}", R"({"x":1})"), -1);
  EXPECT_EQ(db.deleteRecords("people", "{}"), -1);
  SPIFFS.failOpen("w", false);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), original);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
}

TEST_F(PowerLossTest, TornAppendDoesNotCorruptNextRecord) {
  ASSERT_TRUE(db.createList("log"));
  ASSERT_TRUE(add("log", R"({"name":"first"})"));
  // What flash holds after power loss halfway through appending a record.
  SPIFFS.writeRaw(listPath("log"), SPIFFS.readRaw(listPath("log")) + R"({"name":"to)");
  reboot();
  ASSERT_TRUE(add("log", R"({"name":"second"})"));
  EXPECT_EQ(findNames("log", "{}"), (Names{"first", "second"}));
  EXPECT_EQ(db.getRecordCount("log"), 2);
}

TEST_F(PowerLossTest, TornAppendIsCleanedUpByNextRewrite) {
  ASSERT_TRUE(db.createList("log"));
  ASSERT_TRUE(add("log", R"({"name":"first"})"));
  SPIFFS.writeRaw(listPath("log"), SPIFFS.readRaw(listPath("log")) + R"({"name":"to)");
  ASSERT_TRUE(add("log", R"({"name":"second"})"));
  ASSERT_EQ(db.deleteRecords("log", R"({"name":"first"})"), 1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("log")), "{\"name\":\"second\"}\r\n");
}

TEST_F(PowerLossTest, PowerLossDuringAppendLosesOnlyThatRecord) {
  ASSERT_TRUE(db.createList("log"));
  ASSERT_TRUE(add("log", R"({"name":"first"})"));
  SPIFFS.powerLossAfterOpen("a");
  EXPECT_FALSE(add("log", R"({"name":"lost"})"));
  reboot();
  ASSERT_TRUE(add("log", R"({"name":"third"})"));
  EXPECT_EQ(findNames("log", "{}"), (Names{"first", "third"}));
}

// ------------------------------------------------- timestamp lists --------

class TimestampPowerLossTest : public PowerLossTest {
 protected:
  static constexpr long long T0 = 1793640967000LL;
  bool addTs(const String& list, long long ts, const char* id) {
    JsonDocument doc;
    doc["_ts"] = ts;
    doc["id"] = id;
    return db.addRecord(list, doc.as<JsonObject>());
  }
  void seedSeries() {
    ASSERT_TRUE(db.createList("series", true));
    for (int i = 0; i < 5; i++) ASSERT_TRUE(addTs("series", T0 + i * 1000, (std::string("r") + std::to_string(i)).c_str()));
  }
  std::vector<std::string> ids(const String& list, const String& selector = "{}") {
    JsonDocument result;
    db.getRecords(list, selector, &result);
    std::vector<std::string> out;
    for (JsonVariant v : result.as<JsonArray>()) out.push_back(v["id"].as<std::string>());
    return out;
  }
  const std::vector<std::string> all{"r0", "r1", "r2", "r3", "r4"};
};

TEST_F(TimestampPowerLossTest, OutOfOrderAddWritesThroughTempFileAndCleansUp) {
  seedSeries();
  ASSERT_TRUE(addTs("series", T0 - 1000, "older"));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("series").c_str()));
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"older", "r0", "r1", "r2", "r3", "r4"}));
}

TEST_F(TimestampPowerLossTest, PowerLossWhileWritingTempFileDuringInsertKeepsOriginal) {
  seedSeries();
  SPIFFS.powerLossAfterOpen("w");
  EXPECT_FALSE(addTs("series", T0 + 2500, "mid"));
  reboot();
  EXPECT_EQ(ids("series"), all);
  EXPECT_EQ(db.getRecordCount("series"), 5);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
  EXPECT_TRUE(db.isTimestampList("series"));
}

TEST_F(TimestampPowerLossTest, PowerLossBeforeRemovingListDuringInsertRollsForward) {
  seedSeries();
  SPIFFS.powerLossOnRemove(/*partial=*/false);
  addTs("series", T0 + 2500, "mid");
  ASSERT_TRUE(SPIFFS.exists(newPath("series").c_str()));
  reboot();
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"r0", "r1", "r2", "mid", "r3", "r4"}));
  EXPECT_FALSE(SPIFFS.exists(newPath("series").c_str()));
}

TEST_F(TimestampPowerLossTest, PowerLossWhileRemovingListDuringInsertInstallsCompleteNewFile) {
  seedSeries();
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  addTs("series", T0 + 2000, "r2-new");  // replacement of r2 forces a rewrite
  reboot();
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"r0", "r1", "r2-new", "r3", "r4"}));
  EXPECT_EQ(db.getRecordCount("series"), 5);
}

TEST_F(TimestampPowerLossTest, PowerLossDuringAppendLosesOnlyThatRecord) {
  seedSeries();
  SPIFFS.powerLossAfterOpen("a");
  EXPECT_FALSE(addTs("series", T0 + 5000, "lost"));
  reboot();
  ASSERT_TRUE(addTs("series", T0 + 6000, "r6"));
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"r0", "r1", "r2", "r3", "r4", "r6"}));
}

TEST_F(TimestampPowerLossTest, TornAppendIsSkippedAndCleanedUp) {
  seedSeries();
  SPIFFS.writeRaw(listPath("series"), SPIFFS.readRaw(listPath("series")) + "{\"_ts\":179364097");
  reboot();
  EXPECT_EQ(db.getRecordCount("series"), 5);
  EXPECT_EQ(ids("series"), all);
  // the torn line must not be mistaken for the newest record
  ASSERT_TRUE(addTs("series", T0 + 4500, "r4b"));
  ASSERT_TRUE(addTs("series", T0 + 5000, "r5"));
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"r0", "r1", "r2", "r3", "r4", "r4b", "r5"}));
  ASSERT_EQ(db.deleteRecords("series", R"({"id":"r0"})"), 1);
  std::string raw = SPIFFS.readRaw(listPath("series"));
  EXPECT_EQ(raw.find("179364097\r"), std::string::npos);
  EXPECT_EQ(raw.find("179364097\n"), std::string::npos);
}

TEST_F(TimestampPowerLossTest, PowerLossDuringTimestampUpdateKeepsOriginal) {
  seedSeries();
  SPIFFS.powerLossAfterOpen("w");
  JsonDocument upd;
  upd["_ts"] = T0 + 9000;
  upd["id"] = "moved";
  EXPECT_EQ(db.updateRecords("series", R"({"id":"r1"})", upd.as<JsonObject>()), -1);
  reboot();
  EXPECT_EQ(ids("series"), all);
}

TEST_F(TimestampPowerLossTest, PowerLossBetweenMarkerAndListFileOnCreate) {
  // createList(name, true) writes the marker first, then the list file
  SPIFFS.powerLossAfterOpen("w");
  EXPECT_FALSE(db.createList("series", true));
  reboot();
  EXPECT_FALSE(SPIFFS.exists(listPath("series").c_str()));
  EXPECT_FALSE(db.isTimestampList("series"));
  EXPECT_EQ(db.getRecordCount("series"), -1);
  // the stale marker does not affect what the list is recreated as
  ASSERT_TRUE(db.createList("series"));
  EXPECT_FALSE(db.isTimestampList("series"));
  EXPECT_TRUE(add("series", R"({"x":1})"));
}

TEST_F(TimestampPowerLossTest, PowerLossWhileRemovingListFileOnDeleteKeepsList) {
  seedSeries();
  // deleteList removes the list file before the marker; the remove is
  // interrupted so both survive and the list stays timestamp enabled
  SPIFFS.powerLossOnRemove(/*partial=*/false);
  EXPECT_FALSE(db.deleteList("series"));
  reboot();
  EXPECT_TRUE(db.isTimestampList("series"));
  EXPECT_EQ(ids("series"), all);
  EXPECT_TRUE(db.deleteList("series"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(TimestampPowerLossTest, MarkerLeftAfterListFileRemovalIsHarmless) {
  // State after power loss between removing the list file and the marker
  SPIFFS.writeRaw(tsMarkerPath("series"), "");
  reboot();
  EXPECT_EQ(db.getRecordCount("series"), -1);
  EXPECT_FALSE(db.isTimestampList("series"));
  EXPECT_FALSE(addTs("series", T0, "x"));
  Serial.reset();
  Serial.feed("QUARKDB>show lists\n");
  db.processSerialCommand();
  EXPECT_NE(Serial.output().find("No Lists Found"), std::string::npos) << Serial.output();
  ASSERT_TRUE(db.createList("series"));
  EXPECT_FALSE(db.isTimestampList("series"));
  EXPECT_FALSE(SPIFFS.exists(tsMarkerPath("series").c_str()));
}

TEST_F(TimestampPowerLossTest, PowerLossBetweenStateAndAppendIsHarmless) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  // the state is written first; power goes before the record is appended
  SPIFFS.powerLossAfterOpen("a");
  EXPECT_FALSE(addTs("series", T0 + 5000, "lost"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
  EXPECT_NE(SPIFFS.readRaw(tsMarkerPath("series")), tsState(5, T0 + 4000, before.size()));  // overstates
  reboot();
  EXPECT_EQ(db.getRecordCount("series"), 5);
  // the stale state is noticed (file size differs) and the list stays sorted
  ASSERT_TRUE(addTs("series", T0 + 4500, "r4b"));
  ASSERT_TRUE(addTs("series", T0 + 5000, "r5"));
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"r0", "r1", "r2", "r3", "r4", "r4b", "r5"}));
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(7, T0 + 5000, SPIFFS.readRaw(listPath("series")).size()));
}

TEST_F(TimestampPowerLossTest, PowerLossWhileInstallingRewriteLeavesStateCleared) {
  seedSeries();
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  addTs("series", T0 + 2500, "mid");  // rewrite; power goes while the old list is removed
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), "");  // cleared before the swap
  reboot();
  EXPECT_TRUE(db.isTimestampList("series"));
  // the next write rebuilds the state from the recovered list
  ASSERT_TRUE(addTs("series", T0 + 5000, "r5"));
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"r0", "r1", "r2", "mid", "r3", "r4", "r5"}));
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(7, T0 + 5000, SPIFFS.readRaw(listPath("series")).size()));
}

TEST_F(TimestampPowerLossTest, PowerLossWhileWritingStateBeforeAppend) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  SPIFFS.powerLossAfterOpen("w");  // the marker is truncated, nothing more happens
  EXPECT_FALSE(addTs("series", T0 + 5000, "lost"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
  reboot();
  ASSERT_TRUE(addTs("series", T0 + 5000, "r5"));
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"r0", "r1", "r2", "r3", "r4", "r5"}));
}

TEST_F(TimestampPowerLossTest, InterruptedSwapKeepsTimestampBehaviour) {
  SPIFFS.writeRaw(tsMarkerPath("series"), "");
  SPIFFS.writeRaw(newPath("series"), "{\"_ts\":1793640968000,\"id\":\"b\"}\r\n{\"_ts\":1793640969000,\"id\":\"c\"}\r\n");
  reboot();
  EXPECT_TRUE(db.isTimestampList("series"));
  ASSERT_TRUE(addTs("series", 1793640967000LL, "a"));
  EXPECT_EQ(ids("series"), (std::vector<std::string>{"a", "b", "c"}));
  EXPECT_FALSE(add("series", R"({"id":"no-ts"})"));
}
