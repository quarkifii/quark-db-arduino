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

// Cloud backup of every list form: plain JSON lists, compact lists and
// timestamp lists are logged, pushed, snapshotted and restored the same way.
// A restored list keeps its local form: a compact list stays compact and a
// timestamp list stays sorted and unique by "_ts" (a snapshot that would
// break that is refused). Ops and snapshots of a timestamp list carry
// "ts":true so the cloud applies the timestamp rules.
#include "cloud_test_helpers.h"

#include <string>
#include <vector>

enum class Form { Json, Compact, Timestamp };

static const char* formName(Form f) {
  switch (f) {
    case Form::Json: return "Json";
    case Form::Compact: return "Compact";
    default: return "Timestamp";
  }
}

class CloudListTypesTest : public CloudSyncTest {
 protected:
  void createList(const String& list, Form form) {
    switch (form) {
      case Form::Json: ASSERT_TRUE(db.createList(list)); break;
      case Form::Compact: ASSERT_TRUE(db.createList(list, true)); break;
      case Form::Timestamp: ASSERT_TRUE(db.createTimedList(list)); break;
    }
  }
  // Three records added out of "_ts" order (c, a, b)
  void addThree(const String& list) {
    ASSERT_TRUE(add(list, R"({"_ts":3000,"name":"c"})"));
    ASSERT_TRUE(add(list, R"({"_ts":1000,"name":"a"})"));
    ASSERT_TRUE(add(list, R"({"_ts":2000,"name":"b"})"));
  }
  // A synced list of the given form, online and in sync with an empty cloud
  void syncedOnline(const String& list, Form form) {
    createList(list, form);
    ASSERT_TRUE(enableSync());
    ASSERT_TRUE(db.enableListSync(list));
    if (!mqtt.connected()) {
      ASSERT_TRUE(mqtt.connect("esp-1"));
    }
    // syncCloud() queries every synced list: the ones already in sync are
    // answered with what they have, the new one with "nothing" (snapshot)
    ASSERT_EQ(db.syncCloud(), static_cast<int>(onlineLists.size() + 1));
    for (auto& other : onlineLists) {
      ASSERT_TRUE(cloudSends(statusJson(other.c_str(), inst(other), seq(other))));
    }
    ASSERT_TRUE(cloudSends(statusJson(list.c_str(), "", 0)));
    ASSERT_EQ(state(list), "insync");
    onlineLists.push_back(list);
    clearPublished();
  }
  std::vector<String> onlineLists;
  // Every document of the snapshot messages published for the list, in order
  std::vector<std::string> snapshotDocs(const std::string& list) {
    std::vector<std::string> docs;
    for (size_t i = 0; i < publishedCount(); i++) {
      JsonDocument m = message(i);
      if (m["type"] != "snapshot" || m["list"] != list) continue;
      for (JsonVariant d : m["docs"].as<JsonArray>()) {
        std::string s;
        serializeJson(d, s);
        docs.push_back(s);
      }
    }
    return docs;
  }
  // The last chunk of the latest snapshot published for the list
  JsonDocument lastSnapshotChunk(const std::string& list) {
    for (size_t i = publishedCount(); i-- > 0;) {
      JsonDocument m = message(i);
      if (m["type"] == "snapshot" && m["list"] == list && m["last"] == true) return m;
    }
    ADD_FAILURE() << "no final snapshot chunk for " << list;
    return JsonDocument();
  }
  static std::string array(const std::vector<std::string>& docs) {
    std::string out = "[";
    for (size_t i = 0; i < docs.size(); i++) out += (i ? "," : "") + docs[i];
    return out + "]";
  }
  // Puts a synced list into "restoring" with an explicit restoreFromCloud()
  void requestRestore(const String& list) {
    ASSERT_EQ(db.restoreFromCloud(list), 1);
    ASSERT_EQ(state(list), "restoring");
  }
  // Snapshot helper that also sets "ts":true when the cloud copy is a timestamp list
  std::string typedSnapshotJson(const std::string& list, const std::string& inst, long seq,
                                const std::vector<std::string>& docs, Form form) {
    std::string msg = snapshotJson(list, inst, seq, 0, true, array(docs));
    if (form == Form::Timestamp) {
      msg.pop_back();
      msg += R"(,"ts":true})";
    }
    return msg;
  }
  struct BackedUpList {
    std::string inst;
    long seq = 0;
    std::vector<std::string> docs;
    Names names;
    std::string file;
  };
  // Creates, seeds, and syncs "data" of `form` to an empty cloud
  BackedUpList backupList(Form form, bool ascending = false) {
    createList("data", form);
    EXPECT_TRUE(enableSync());
    EXPECT_TRUE(db.enableListSync("data"));
    if (ascending) {
      EXPECT_TRUE(add("data", R"({"_ts":1000,"name":"a"})"));
      EXPECT_TRUE(add("data", R"({"_ts":2000,"name":"b"})"));
      EXPECT_TRUE(add("data", R"({"_ts":3000,"name":"c"})"));
    } else {
      addThree("data");
    }
    EXPECT_EQ(connectAndSync(), 1);
    EXPECT_TRUE(cloudSends(statusJson("data", "", 0)));
    EXPECT_EQ(state("data"), "insync");
    BackedUpList out;
    out.inst = inst("data");
    out.seq = seq("data");
    out.docs = snapshotDocs("data");
    out.names = findNames("data", "{}");
    out.file = SPIFFS.readRaw(listPath("data"));
    return out;
  }
  std::vector<std::string> opsOf(const std::string& list) {
    std::vector<std::string> ops;
    for (auto& line : oplogLines(list)) {
      JsonDocument d;
      deserializeJson(d, line);
      ops.push_back(d["op"].as<std::string>());
    }
    return ops;
  }
  int rangeCount(const String& list, long long from, long long to) {
    JsonDocument r;
    return db.getRecords(list, "{}", from, to, true, &r);
  }
};

// ------------------------------------------------------------- oplog ----

TEST_F(CloudListTypesTest, TimestampListChangesAreLoggedLikeAPlainList) {
  createList("ts", Form::Timestamp);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("ts"));
  addThree("ts");
  ASSERT_TRUE(add("ts", R"({"name":"b2","_ts":2000})"));       // replaces "b"
  ASSERT_EQ(update("ts", R"({"name":"a"})", R"({"name":"a1"})"), 1);   // keeps its "_ts"
  ASSERT_EQ(update("ts", R"({"name":"c"})", R"({"_ts":4000,"name":"c1"})"), 1);  // moves
  ASSERT_EQ(db.deleteRecords("ts", R"({"name":"a1"})"), 1);
  JsonDocument batch;
  deserializeJson(batch, R"([{"_ts":5000,"name":"d"},{"_ts":6000,"name":"e"}])");
  ASSERT_EQ(db.addRecords("ts", batch.as<JsonArray>()), 2);
  EXPECT_EQ(opsOf("ts"), (std::vector<std::string>{"add", "add", "add", "add", "update", "update", "delete", "add", "add"}));
  auto lines = oplogLines("ts");
  for (size_t i = 0; i < lines.size(); i++) {
    JsonDocument d;
    ASSERT_FALSE(deserializeJson(d, lines[i]));
    EXPECT_EQ(d["seq"].as<long>(), static_cast<long>(i + 1)) << lines[i];
  }
  // Added records are logged as stored, "_ts" first
  EXPECT_NE(lines[3].find(R"("doc":{"_ts":2000,"name":"b2","_idx":4})"), std::string::npos) << lines[3];
  EXPECT_EQ(seq("ts"), 9);
  EXPECT_EQ(findNames("ts", "{}"), (Names{"b2", "c1", "d", "e"}));
}

TEST_F(CloudListTypesTest, RefusedOrSkippedTimestampRecordsAreNotLogged) {
  createList("ts", Form::Timestamp);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("ts"));
  EXPECT_FALSE(add("ts", R"({"name":"no ts"})"));
  EXPECT_FALSE(add("ts", R"({"_ts":1000})"));
  EXPECT_FALSE(add("ts", R"({"_ts":"soon","name":"x"})"));
  EXPECT_EQ(update("ts", "{}", R"({"_ts":9000,"name":"y"})"), 0);  // nothing to move
  EXPECT_TRUE(oplogLines("ts").empty());
  db.setMaxRecords(2);
  JsonDocument batch;
  deserializeJson(batch, R"([{"_ts":3000,"name":"c"},{"_ts":1000,"name":"a"},{"_ts":2000,"name":"b"}])");
  ASSERT_EQ(db.addRecords("ts", batch.as<JsonArray>()), 2);
  EXPECT_EQ(oplogLines("ts").size(), 2u) << "only the stored records";
  EXPECT_EQ(seq("ts"), 2);
}

TEST_F(CloudListTypesTest, OfflineTimestampChangesAreReplayedInOrder) {
  createList("ts", Form::Timestamp);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("ts"));
  ASSERT_EQ(connectAndSync(), 1);
  ASSERT_TRUE(cloudSends(statusJson("ts", inst("ts"), 0)));
  mqtt.disconnect();
  addThree("ts");
  ASSERT_EQ(db.deleteRecords("ts", R"({"name":"c"})"), 1);
  clearPublished();
  ASSERT_EQ(connectAndSync(), 1);
  ASSERT_TRUE(cloudSends(statusJson("ts", inst("ts"), 0)));
  std::vector<long> seqs;
  for (size_t i = 0; i < publishedCount(); i++) {
    JsonDocument m = message(i);
    if (m["type"] != "op") continue;
    EXPECT_EQ(m["ts"], true) << payload(i);
    seqs.push_back(m["seq"].as<long>());
  }
  EXPECT_EQ(seqs, (std::vector<long>{1, 2, 3, 4}));
  EXPECT_EQ(cloudSeq("ts"), 4);
}

// ------------------------------------------------------- "ts" flag ----

TEST_F(CloudListTypesTest, OnlyTimestampListMessagesCarryTheTsFlag) {
  syncedOnline("ts", Form::Timestamp);
  syncedOnline("plain", Form::Json);
  syncedOnline("packed", Form::Compact);
  addThree("ts");
  addThree("plain");
  addThree("packed");
  ASSERT_GT(db.syncCloud(), 0);  // queries too
  int checked = 0;
  for (size_t i = 0; i < publishedCount(); i++) {
    JsonDocument m = message(i);
    bool isTs = m["list"] == "ts";
    EXPECT_EQ(m["ts"].is<bool>(), isTs) << payload(i);
    if (isTs) {
      EXPECT_EQ(m["ts"], true) << payload(i);
    }
    checked++;
  }
  EXPECT_GE(checked, 12);
}

// --------------------------------------------------------- snapshots ----

TEST_F(CloudListTypesTest, TimestampSnapshotIsSortedWithTsFirstAndFlagged) {
  createList("ts", Form::Timestamp);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("ts"));
  addThree("ts");
  ASSERT_EQ(connectAndSync(), 1);
  ASSERT_TRUE(cloudSends(statusJson("ts", "", 0)));
  auto docs = snapshotDocs("ts");
  EXPECT_EQ(docs, (std::vector<std::string>{R"({"_ts":1000,"name":"a","_idx":2})", R"({"_ts":2000,"name":"b","_idx":3})",
                                            R"({"_ts":3000,"name":"c","_idx":1})"}));
  JsonDocument last = lastSnapshotChunk("ts");
  EXPECT_EQ(last["ts"], true);
  EXPECT_EQ(last["count"], 3);
  EXPECT_EQ(last["crc"].as<unsigned long>(), crcOfDocs(docs));
}

TEST_F(CloudListTypesTest, TimestampSnapshotSkipsLinesReadsIgnore) {
  createList("ts", Form::Timestamp);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("ts"));
  addThree("ts");
  // A hand edited line without "_ts": reads ignore it, so does the snapshot
  SPIFFS.writeRaw(listPath("ts"), SPIFFS.readRaw(listPath("ts")) + "{\"name\":\"stray\"}\r\n");
  ASSERT_EQ(db.getRecordCount("ts"), 3);
  ASSERT_EQ(connectAndSync(), 1);
  ASSERT_TRUE(cloudSends(statusJson("ts", "", 0)));
  EXPECT_EQ(snapshotDocs("ts").size(), 3u);
  EXPECT_EQ(lastSnapshotChunk("ts")["count"], 3);
}

TEST_F(CloudListTypesTest, CompactSnapshotCarriesEveryRecordAsJson) {
  createList("packed", Form::Compact);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("packed"));
  addThree("packed");
  ASSERT_EQ(connectAndSync(), 1);
  ASSERT_TRUE(cloudSends(statusJson("packed", "", 0)));
  auto docs = snapshotDocs("packed");
  EXPECT_EQ(docs, (std::vector<std::string>{R"({"_ts":3000,"name":"c","_idx":1})", R"({"_ts":1000,"name":"a","_idx":2})",
                                            R"({"_ts":2000,"name":"b","_idx":3})"}));
  JsonDocument last = lastSnapshotChunk("packed");
  EXPECT_FALSE(last["ts"].is<bool>());
  EXPECT_EQ(last["count"], 3);
  EXPECT_EQ(last["crc"].as<unsigned long>(), crcOfDocs(docs));
}

TEST_F(CloudListTypesTest, CompactSnapshotIsChunkedLikeAPlainOne) {
  config.maxPayloadBytes = 300;
  createList("packed", Form::Compact);
  createList("plain", Form::Json);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("packed"));
  ASSERT_TRUE(db.enableListSync("plain"));
  for (int i = 0; i < 12; i++) {
    std::string doc = R"({"_ts":)" + std::to_string(1000 + i) + R"(,"name":"n)" + std::to_string(i) + R"("})";
    ASSERT_TRUE(add("packed", doc.c_str()));
    ASSERT_TRUE(add("plain", doc.c_str()));
  }
  ASSERT_EQ(connectAndSync(), 2);
  ASSERT_TRUE(cloudSends(statusJson("packed", "", 0)));
  ASSERT_TRUE(cloudSends(statusJson("plain", "", 0)));
  EXPECT_EQ(snapshotDocs("packed"), snapshotDocs("plain"));
  EXPECT_EQ(snapshotDocs("packed").size(), 12u);
  int packedChunks = 0, plainChunks = 0;
  for (size_t i = 0; i < publishedCount(); i++) {
    JsonDocument m = message(i);
    if (m["type"] != "snapshot") continue;
    EXPECT_LE(payload(i).size(), 300u);
    (m["list"] == "packed" ? packedChunks : plainChunks)++;
  }
  EXPECT_GT(packedChunks, 1);
  EXPECT_EQ(packedChunks, plainChunks);
}

TEST_F(CloudListTypesTest, SnapshotIsNotCommittedWhenTheHeapRunsOut) {
  createList("packed", Form::Compact);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("packed"));
  addThree("packed");
  ASSERT_EQ(connectAndSync(), 1);
  ESP.setFreeHeap(1000);
  cloudSends(statusJson("packed", "", 0));
  ESP.reset();
  for (size_t i = 0; i < publishedCount(); i++) {
    JsonDocument m = message(i);
    EXPECT_FALSE(m["type"] == "snapshot" && m["last"] == true) << "an incomplete snapshot must not be committed";
  }
  EXPECT_NE(state("packed"), "insync");
}

// ---------------------------------------------- backup and restore ----

class CloudListTypesRoundTrip : public CloudListTypesTest, public ::testing::WithParamInterface<Form> {};

// Back up a list, wipe the flash, recreate the list the same way and let the
// automatic restore bring the cloud copy back: same records, same form
TEST_P(CloudListTypesRoundTrip, WipedListIsRestoredInItsOwnForm) {
  const Form form = GetParam();
  createList("data", form);
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("data"));
  addThree("data");
  ASSERT_EQ(connectAndSync(), 1);
  ASSERT_TRUE(cloudSends(statusJson("data", "", 0)));
  ASSERT_EQ(state("data"), "insync");
  const std::string cloudInst = inst("data");
  const long cloudSeqValue = seq("data");
  const std::vector<std::string> cloudDocs = snapshotDocs("data");
  ASSERT_EQ(cloudDocs.size(), 3u);
  const Names before = findNames("data", "{}");
  const std::string fileBefore = SPIFFS.readRaw(listPath("data"));

  // Flash wiped: the sketch creates the list again and syncs it. The new
  // list has a new instance id, so only a forced restore pulls the backup
  SPIFFS.reset();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  config.forceRestore = true;
  ASSERT_TRUE(enableSync());
  createList("data", form);
  ASSERT_TRUE(db.enableListSync("data"));
  ASSERT_NE(inst("data"), cloudInst);
  clearPublished();
  ASSERT_EQ(db.syncCloud(), 1);
  ASSERT_TRUE(cloudSends(statusJson("data", cloudInst, cloudSeqValue)));
  ASSERT_EQ(state("data"), "restoring");
  ASSERT_TRUE(cloudSends(snapshotJson("data", cloudInst, cloudSeqValue, 0, true, array(cloudDocs))));

  EXPECT_EQ(state("data"), "insync");
  EXPECT_EQ(inst("data"), cloudInst);
  EXPECT_EQ(seq("data"), cloudSeqValue);
  EXPECT_EQ(findNames("data", "{}"), before);
  EXPECT_EQ(SPIFFS.readRaw(listPath("data")), fileBefore) << "byte for byte the list that was backed up";
  EXPECT_EQ(db.isTimestampList("data"), form == Form::Timestamp);
  EXPECT_EQ(SPIFFS.readRaw(listPath("data")).compare(0, 6, compactHeader()) == 0, form == Form::Compact);
  EXPECT_FALSE(SPIFFS.exists(restorePath("data").c_str()));

  // The restored list keeps working like any list of its form
  ASSERT_TRUE(add("data", R"({"_ts":4000,"name":"d"})"));
  ASSERT_TRUE(add("data", R"({"_ts":500,"name":"z"})"));
  EXPECT_EQ(db.getRecordCount("data"), 5);
  if (form == Form::Timestamp) {
    EXPECT_EQ(findNames("data", "{}"), (Names{"z", "a", "b", "c", "d"}));
    EXPECT_EQ(rangeCount("data", 1500, QUARKDB_TS_OPEN_END), 3);
  }
  // ... and syncs on from the cloud's sequence number
  auto ops = opsOf("data");
  EXPECT_EQ(ops, (std::vector<std::string>{"add", "add"}));
  EXPECT_EQ(seq("data"), cloudSeqValue + 2);
}

// Runtime SPIFFS format without rebooting or recreating the list: RAM oplog
// state still exists so restoreFromCloud() sends a restore request, and the
// restored list keeps the form remembered in RAM when the cloud replies.
TEST_P(CloudListTypesRoundTrip, RuntimeFormatWithoutRebootRestoresSameTypeWithoutCreatingList) {
  const Form form = GetParam();
  const BackedUpList cloud = backupList(form);
  ASSERT_EQ(cloud.docs.size(), 3u);

  // Format SPIFFS at runtime without calling db.init() or createList()
  SPIFFS.reset();
  clearPublished();
  ASSERT_EQ(db.restoreFromCloud("data"), 1);
  ASSERT_EQ(state("data"), "restoring");
  ASSERT_TRUE(cloudSends(typedSnapshotJson("data", cloud.inst, cloud.seq, cloud.docs, form)));

  EXPECT_EQ(state("data"), "insync");
  EXPECT_EQ(findNames("data", "{}"), cloud.names);
  EXPECT_EQ(db.isTimestampList("data"), form == Form::Timestamp);
  EXPECT_EQ(SPIFFS.readRaw(listPath("data")).compare(0, 6, compactHeader()) == 0, form == Form::Compact);
  EXPECT_EQ(SPIFFS.readRaw(listPath("data")), cloud.file);
}

// Flash formatted and device rebooted without creating the list first: RAM
// oplog state is gone and no list/sync files exist, so sync starts for 0 lists
// and restoreFromCloud() returns -1.
TEST_P(CloudListTypesRoundTrip, FormattedAndRebootedWithoutCreateListCannotRestore) {
  const Form form = GetParam();
  backupList(form);

  SPIFFS.reset();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  ASSERT_TRUE(enableSync());

  EXPECT_EQ(db.syncCloud(), 0);
  EXPECT_FALSE(db.enableListSync("data"));
  EXPECT_FALSE(db.isListSyncEnabled("data"));
  EXPECT_EQ(db.restoreFromCloud("data"), -1);
}

// Flash formatted and device rebooted, then the sketch recreates the list with
// a different type before restoring from a cloud that sends no "listType": the
// restored list keeps the newly created local type rather than reverting to the backed-up type.
TEST_P(CloudListTypesRoundTrip, FormattedAndRebootedWithChangedListTypeKeepsNewTypeOnRestore) {
  const Form originalForm = GetParam();
  const BackedUpList cloud = backupList(originalForm, /*ascending=*/true);
  ASSERT_EQ(cloud.docs.size(), 3u);

  for (Form nextForm : {Form::Json, Form::Compact, Form::Timestamp}) {
    if (nextForm == originalForm) continue;
    SCOPED_TRACE(std::string(formName(originalForm)) + " -> " + formName(nextForm));

    SPIFFS.reset();
    mqtt.reset();
    mqtt.setBufferSize(4096);
    ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
    ASSERT_TRUE(enableSync());
    ASSERT_TRUE(mqtt.connect("esp-1"));

    createList("data", nextForm);
    ASSERT_TRUE(db.enableListSync("data"));
    clearPublished();
    ASSERT_EQ(db.restoreFromCloud("data"), 1);
    ASSERT_EQ(state("data"), "restoring");
    ASSERT_TRUE(cloudSends(typedSnapshotJson("data", cloud.inst, cloud.seq, cloud.docs, originalForm)));

    EXPECT_EQ(state("data"), "insync");
    EXPECT_EQ(db.getRecordCount("data"), 3);
    EXPECT_EQ(findNames("data", "{}"), cloud.names);
    EXPECT_EQ(db.isTimestampList("data"), nextForm == Form::Timestamp);
    EXPECT_EQ(SPIFFS.readRaw(listPath("data")).compare(0, 6, compactHeader()) == 0, nextForm == Form::Compact);
  }
}

INSTANTIATE_TEST_SUITE_P(CloudListTypes, CloudListTypesRoundTrip,
                         ::testing::Values(Form::Json, Form::Compact, Form::Timestamp),
                         [](const ::testing::TestParamInfo<Form>& p) { return formName(p.param); });

// ------------------------------------------------------- "listType" ----

// The type the cloud backed up decides, whatever the local list is
class CloudListTypeRestore : public CloudListTypesTest, public ::testing::WithParamInterface<Form> {
 protected:
  std::string typed(const char* listType, const std::string& docs) {
    std::string m = snapshotJson("data", "c1", 7, 0, true, docs);
    return m.substr(0, m.size() - 1) + ",\"listType\":\"" + listType + "\"}";
  }
  void expectType(const std::string& listType) {
    EXPECT_EQ(db.isTimestampList("data"), listType == "timestamp");
    EXPECT_EQ(SPIFFS.readRaw(listPath("data")).compare(0, 6, compactHeader()) == 0, listType == "compact");
    if (listType == "cached") {
      EXPECT_TRUE(db.isCachedListEnabled("data"));
    }
    if (listType == "compact" || listType == "timestamp") {
      EXPECT_FALSE(db.isCachedListEnabled("data"));
    }
  }
  const std::string kDocs = R"([{"_ts":1000,"name":"a"},{"_ts":2000,"name":"b"}])";
};

TEST_P(CloudListTypeRestore, CloudTypeReplacesTheLocalType) {
  for (const char* listType : {"jsonl", "cached", "compact", "timestamp"}) {
    SCOPED_TRACE(listType);
    SPIFFS.reset();
    mqtt.reset();
    mqtt.setBufferSize(4096);
    onlineLists.clear();
    ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
    syncedOnline("data", GetParam());
    if (GetParam() == Form::Json) {
      ASSERT_TRUE(db.enableCachedList("data"));
    }
    ASSERT_TRUE(add("data", R"({"_ts":9000,"name":"local"})"));
    requestRestore("data");
    ASSERT_TRUE(cloudSends(typed(listType, kDocs)));
    EXPECT_EQ(state("data"), "insync");
    expectType(listType);
    EXPECT_EQ(findNames("data", "{}"), (Names{"a", "b"}));
    // It behaves and is reported in dbStatus as that type, also after a reset
    clearPublished();
    ASSERT_TRUE(add("data", R"({"_ts":500,"name":"z"})"));
    if (std::string(listType) != "jsonl") {  // caching is a local setting: a cached list stays cached
      ASSERT_TRUE(cloudSends(R"({"type":"getReport"})"));
      EXPECT_EQ(message(1)["listConfig"][0]["type"].as<std::string>(), listType);
    }
    const Names want = std::string(listType) == "timestamp" ? Names{"z", "a", "b"} : Names{"a", "b", "z"};
    EXPECT_EQ(findNames("data", "{}"), want);
    mqtt.disconnect();
    reboot();
    expectType(listType);
    EXPECT_EQ(findNames("data", "{}"), want);
  }
}

TEST_P(CloudListTypeRestore, ListLostBeforeARebootComesBackAsItsType) {
  syncedOnline("data", GetParam());
  mqtt.disconnect();
  SPIFFS.remove(listPath("data").c_str());
  SPIFFS.remove(tsMarkerPath("data").c_str());
  reboot();
  const char* listType = GetParam() == Form::Json ? "jsonl" : GetParam() == Form::Compact ? "compact" : "timestamp";
  ASSERT_TRUE(mqtt.connect("esp-1"));
  requestRestore("data");
  ASSERT_TRUE(cloudSends(typed(listType, kDocs)));
  expectType(listType);
  EXPECT_EQ(findNames("data", "{}"), (Names{"a", "b"}));
}

TEST_P(CloudListTypeRestore, UnknownTypeKeepsTheLocalForm) {
  syncedOnline("data", GetParam());
  requestRestore("data");
  ASSERT_TRUE(cloudSends(typed("future", kDocs)));
  expectType(GetParam() == Form::Json ? "jsonl" : GetParam() == Form::Compact ? "compact" : "timestamp");
  EXPECT_EQ(findNames("data", "{}"), (Names{"a", "b"}));
}

// A restore that changes the type but cannot be installed changes nothing
TEST_P(CloudListTypeRestore, FailedInstallKeepsListAndType) {
  for (const char* listType : {"jsonl", "compact", "timestamp"}) {
    SCOPED_TRACE(listType);
    SPIFFS.reset();
    mqtt.reset();
    mqtt.setBufferSize(4096);
    onlineLists.clear();
    ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
    syncedOnline("data", GetParam());
    ASSERT_TRUE(add("data", R"({"_ts":9000,"name":"local"})"));
    const std::string file = SPIFFS.readRaw(listPath("data"));
    requestRestore("data");
    SPIFFS.failRename();
    EXPECT_FALSE(cloudSends(typed(listType, kDocs)));
    SPIFFS.failRename(false);
    EXPECT_EQ(SPIFFS.readRaw(listPath("data")), file);
    EXPECT_EQ(db.isTimestampList("data"), GetParam() == Form::Timestamp);
    EXPECT_EQ(findNames("data", "{}"), (Names{"local"}));
  }
}

// Unsorted records can never become a timestamp list
TEST_P(CloudListTypeRestore, UnsortedTimestampCopyIsRefused) {
  syncedOnline("data", GetParam());
  ASSERT_TRUE(add("data", R"({"_ts":9000,"name":"local"})"));
  requestRestore("data");
  EXPECT_FALSE(cloudSends(typed("timestamp", R"([{"_ts":2000,"name":"b"},{"_ts":1000,"name":"a"}])")));
  EXPECT_EQ(db.isTimestampList("data"), GetParam() == Form::Timestamp);
  EXPECT_EQ(findNames("data", "{}"), (Names{"local"}));
}

INSTANTIATE_TEST_SUITE_P(CloudListTypes, CloudListTypeRestore,
                         ::testing::Values(Form::Json, Form::Compact, Form::Timestamp),
                         [](const ::testing::TestParamInfo<Form>& p) { return formName(p.param); });

TEST_F(CloudListTypesTest, RestoredTimestampRecordsAreStoredWithTsFirst) {
  syncedOnline("ts", Form::Timestamp);
  requestRestore("ts");
  ASSERT_TRUE(cloudSends(snapshotJson("ts", "c1", 7, 0, true,
                                      R"([{"name":"a","_ts":1000},{"v":2,"name":"b","_ts":2000}])")));
  EXPECT_EQ(jsonLines(SPIFFS.readRaw(listPath("ts"))),
            (std::vector<std::string>{R"({"_ts":1000,"name":"a"})", R"({"_ts":2000,"v":2,"name":"b"})"}));
  EXPECT_EQ(db.getRecordCount("ts"), 2);
  EXPECT_EQ(rangeCount("ts", 1000, QUARKDB_TS_OPEN_END), 1);
}

TEST_F(CloudListTypesTest, TimestampRestoreAcrossChunksMustStayAscending) {
  syncedOnline("ts", Form::Timestamp);
  requestRestore("ts");
  ASSERT_TRUE(cloudSends(snapshotJson("ts", "c1", 7, 0, false, R"([{"_ts":1000,"name":"a"},{"_ts":2000,"name":"b"}])")));
  ASSERT_TRUE(cloudSends(snapshotJson("ts", "c1", 7, 1, true, R"([{"_ts":3000,"name":"c"}])")));
  EXPECT_EQ(findNames("ts", "{}"), (Names{"a", "b", "c"}));

  syncedOnline("ts2", Form::Timestamp);
  ASSERT_TRUE(add("ts2", R"({"_ts":9,"name":"keep"})"));
  requestRestore("ts2");
  ASSERT_TRUE(cloudSends(snapshotJson("ts2", "c2", 7, 0, false, R"([{"_ts":2000,"name":"b"}])")));
  EXPECT_FALSE(cloudSends(snapshotJson("ts2", "c2", 7, 1, true, R"([{"_ts":1000,"name":"a"}])")));
  EXPECT_EQ(findNames("ts2", "{}"), (Names{"keep"}));
  EXPECT_FALSE(SPIFFS.exists(restorePath("ts2").c_str()));
}

TEST_F(CloudListTypesTest, TimestampRestoreThatWouldBreakTheListIsRefused) {
  const std::vector<std::string> bad = {
      R"([{"_ts":2000,"name":"b"},{"_ts":1000,"name":"a"}])",  // not ascending
      R"([{"_ts":1000,"name":"a"},{"_ts":1000,"name":"b"}])",  // duplicate "_ts"
      R"([{"_ts":1000,"name":"a"},{"name":"no ts"}])",          // missing
      R"([{"_ts":"1000","name":"a"}])",                         // not an integer
      R"([{"_ts":-5,"name":"a"}])",                             // negative
      R"([{"_ts":1000}])",                                      // nothing but "_ts"
  };
  syncedOnline("ts", Form::Timestamp);
  ASSERT_TRUE(add("ts", R"({"_ts":42,"name":"keep"})"));
  const std::string file = SPIFFS.readRaw(listPath("ts"));
  for (auto& docs : bad) {
    requestRestore("ts");
    EXPECT_FALSE(cloudSends(snapshotJson("ts", "c1", 7, 0, true, docs))) << docs;
    EXPECT_EQ(state("ts"), "unknown") << docs;
    EXPECT_EQ(SPIFFS.readRaw(listPath("ts")), file) << docs;
    EXPECT_FALSE(SPIFFS.exists(restorePath("ts").c_str())) << docs;
  }
  EXPECT_EQ(findNames("ts", "{}"), (Names{"keep"}));
  EXPECT_EQ(rangeCount("ts", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END), 1);
}

TEST_F(CloudListTypesTest, PlainListsTakeRecordsInAnyOrder) {
  syncedOnline("plain", Form::Json);
  requestRestore("plain");
  ASSERT_TRUE(cloudSends(snapshotJson("plain", "c1", 7, 0, true,
                                      R"([{"_ts":2000,"name":"b"},{"_ts":2000,"name":"b"},{"name":"x"}])")));
  EXPECT_EQ(findNames("plain", "{}"), (Names{"b", "b", "x"}));
}

TEST_F(CloudListTypesTest, RestoreIntoACompactListKeepsItCompact) {
  syncedOnline("packed", Form::Compact);
  ASSERT_TRUE(add("packed", R"({"name":"old"})"));
  requestRestore("packed");
  ASSERT_TRUE(cloudSends(snapshotJson("packed", "c1", 7, 0, false, R"([{"name":"a","n":1}])")));
  ASSERT_TRUE(cloudSends(snapshotJson("packed", "c1", 7, 1, true, R"([{"name":"b","n":2}])")));
  std::string raw = SPIFFS.readRaw(listPath("packed"));
  EXPECT_EQ(raw.compare(0, 6, compactHeader()), 0);
  EXPECT_EQ(raw.find("{\"name\""), std::string::npos) << "records are MessagePack frames, not JSON text";
  EXPECT_EQ(findNames("packed", "{}"), (Names{"a", "b"}));
  EXPECT_EQ(db.deleteRecords("packed", R"({"n":1})"), 1);
  EXPECT_EQ(findNames("packed", "{}"), (Names{"b"}));
}

// Restoring a cached list keeps caching enabled.
TEST_F(CloudListTypesTest, RestoreIntoACachedListKeepsCacheEnabled) {
  syncedOnline("mem", Form::Json);
  ASSERT_TRUE(db.enableCachedList("mem"));
  ASSERT_TRUE(db.isCachedListEnabled("mem"));
  ASSERT_TRUE(add("mem", R"({"name":"old"})"));

  requestRestore("mem");
  ASSERT_TRUE(cloudSends(snapshotJson("mem", "c1", 7, 0, true, R"([{"name":"a","n":1},{"name":"b","n":2}])")));
  EXPECT_EQ(findNames("mem", "{}"), (Names{"a", "b"}));
  EXPECT_TRUE(db.isCachedListEnabled("mem"));
  EXPECT_TRUE(SPIFFS.exists(cachePath("mem").c_str()));
}

// Lost timestamp list recovery + replaying a local add whose "_ts" already
// exists in the cloud copy: the device replaces the record in place (staying
// sorted and unique) and flags the replayed op with "ts":true. If a buggy
// cloud instead appends that "_ts" to the end, a later restore refuses it.
TEST_F(CloudListTypesTest, TimestampLostListReplayReplacesExistingTsAndRefusesCloudDuplicate) {
  const BackedUpList cloud = backupList(Form::Timestamp, /*ascending=*/true);
  ASSERT_EQ(cloud.docs.size(), 3u);

  // Local list files are lost, recreated as timestamp, and seeded with "_ts":1000
  SPIFFS.remove(listPath("data").c_str());
  SPIFFS.remove(tsMarkerPath("data").c_str());
  config.restoreOnMismatch = true;
  reboot();
  ASSERT_TRUE(db.createTimedList("data"));
  ASSERT_TRUE(add("data", R"({"_ts":1000,"name":"a-new"})"));
  clearPublished();

  ASSERT_EQ(connectAndSync(), 1);
  ASSERT_TRUE(cloudSends(statusJson("data", cloud.inst, cloud.seq)));
  ASSERT_EQ(state("data"), "restoring");
  clearPublished();
  ASSERT_TRUE(cloudSends(typedSnapshotJson("data", cloud.inst, cloud.seq, cloud.docs, Form::Timestamp)));

  EXPECT_TRUE(db.isTimestampList("data"));
  EXPECT_EQ(db.getRecordCount("data"), 3);
  EXPECT_EQ(findNames("data", "{}"), (Names{"a-new", "b", "c"}));
  ASSERT_EQ(types(), (std::vector<std::string>{"op"}));
  EXPECT_EQ(message(0)["op"], "add");
  EXPECT_EQ(message(0)["ts"], true);
  EXPECT_EQ(message(0)["doc"]["_ts"], 1000);

  // If the cloud appended the replayed "_ts":1000 at the end instead of replacing,
  // a subsequent force restore refuses the non-ascending snapshot.
  std::vector<std::string> badCloudDocs = cloud.docs;
  badCloudDocs.push_back(R"({"_ts":1000,"name":"a-new"})");
  SPIFFS.reset();
  mqtt.reset();
  mqtt.setBufferSize(4096);
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  config.forceRestore = true;
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.createTimedList("data"));
  ASSERT_TRUE(add("data", R"({"_ts":500,"name":"keep"})"));
  ASSERT_TRUE(db.enableListSync("data"));
  clearPublished();

  ASSERT_EQ(connectAndSync(), 1);
  ASSERT_TRUE(cloudSends(statusJson("data", cloud.inst, cloud.seq + 1)));
  ASSERT_EQ(state("data"), "restoring");
  EXPECT_FALSE(cloudSends(typedSnapshotJson("data", cloud.inst, cloud.seq + 1, badCloudDocs, Form::Timestamp)));
  EXPECT_EQ(state("data"), "unknown");
  EXPECT_EQ(findNames("data", "{}"), (Names{"keep"}));
}

TEST_F(CloudListTypesTest, RestoreBeyondMaxRecordsIsRefusedForEveryForm) {
  for (Form form : {Form::Json, Form::Compact, Form::Timestamp}) {
    SCOPED_TRACE(formName(form));
    SPIFFS.reset();
    onlineLists.clear();
    mqtt.reset();
    mqtt.setBufferSize(4096);
    ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
    db.setMaxRecords(2);
    syncedOnline("data", form);
    ASSERT_TRUE(add("data", R"({"_ts":1,"name":"keep"})"));
    requestRestore("data");
    EXPECT_FALSE(cloudSends(snapshotJson("data", "c1", 7, 0, true,
                                         R"([{"_ts":10,"name":"a"},{"_ts":20,"name":"b"},{"_ts":30,"name":"c"}])")));
    EXPECT_EQ(findNames("data", "{}"), (Names{"keep"}));
    EXPECT_FALSE(SPIFFS.exists(restorePath("data").c_str()));
    // Exactly max records is fine
    requestRestore("data");
    EXPECT_TRUE(cloudSends(snapshotJson("data", "c1", 7, 0, true, R"([{"_ts":10,"name":"a"},{"_ts":20,"name":"b"}])")));
    EXPECT_EQ(findNames("data", "{}"), (Names{"a", "b"}));
  }
}

TEST_F(CloudListTypesTest, RestoredTimestampListHasNoStaleState) {
  syncedOnline("ts", Form::Timestamp);
  addThree("ts");
  ASSERT_EQ(db.getRecordCount("ts"), 3);  // state cached in the marker
  requestRestore("ts");
  ASSERT_TRUE(cloudSends(snapshotJson("ts", "c1", 7, 0, true, R"([{"_ts":100,"name":"p"}])")));
  EXPECT_EQ(db.getRecordCount("ts"), 1);
  // An append after the restore goes after the restored record, not after 3000
  ASSERT_TRUE(add("ts", R"({"_ts":200,"name":"q"})"));
  EXPECT_EQ(findNames("ts", "{}"), (Names{"p", "q"}));
  EXPECT_EQ(rangeCount("ts", 150, QUARKDB_TS_OPEN_END), 1);
}

TEST_F(CloudListTypesTest, PowerLossWhileInstallingATimestampRestoreLeavesAConsistentList) {
  syncedOnline("ts", Form::Timestamp);
  addThree("ts");
  ASSERT_EQ(db.getRecordCount("ts"), 3);
  requestRestore("ts");
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  cloudSends(snapshotJson("ts", "c1", 7, 0, true, R"([{"_ts":100,"name":"p"},{"_ts":200,"name":"q"}])"));
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  ASSERT_TRUE(db.isTimestampList("ts"));
  Names names = findNames("ts", "{}");
  EXPECT_TRUE(names == (Names{"a", "b", "c"}) || names == (Names{"p", "q"})) << "old or new, never a mix";
  EXPECT_EQ(db.getRecordCount("ts"), static_cast<int>(names.size()));
  ASSERT_TRUE(add("ts", R"({"_ts":9999,"name":"z"})"));
  EXPECT_EQ(findNames("ts", "{}").back(), "z");
}

// --------------------------------------------------------- imports ----

TEST_F(CloudListTypesTest, ImportedTimestampListIsSentAsAFlaggedSnapshot) {
  syncedOnline("ts", Form::Timestamp);
  addThree("ts");
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  ASSERT_EQ(db.deleteRecords("ts", "{}"), 3);
  clearPublished();
  ASSERT_TRUE(db.importAll("/backup.dm"));
  ASSERT_TRUE(db.isTimestampList("ts"));
  auto docs = snapshotDocs("ts");
  EXPECT_EQ(docs.size(), 3u);
  EXPECT_EQ(lastSnapshotChunk("ts")["ts"], true);
  EXPECT_TRUE(oplogLines("ts").empty());
  EXPECT_EQ(cloudSeq("ts"), seq("ts"));
}

// ------------------------------------- oplog and sync, every list form ----
// The same writes, through the API and the CLI, give the same oplog and the
// same published ops whatever the list form; only a timestamp list adds
// "ts":true.

class CloudListTypesSync : public CloudListTypesTest, public ::testing::WithParamInterface<Form> {
 protected:
  std::string cli(const std::string& line) {
    Serial.reset();
    Serial.feed(line + "\n");
    db.processSerialCommand();
    return Serial.output();
  }
  // The published "op" messages for the list, in publish order
  std::vector<JsonDocument> publishedOps(const std::string& list) {
    std::vector<JsonDocument> ops;
    for (size_t i = 0; i < publishedCount(); i++) {
      JsonDocument m = message(i);
      if (m["type"] == "op" && m["list"] == list) ops.push_back(m);
    }
    return ops;
  }
  void expectTsFlag(const JsonDocument& m) {
    if (GetParam() == Form::Timestamp) {
      EXPECT_EQ(m["ts"], true);
    } else {
      EXPECT_FALSE(m["ts"].is<bool>());
    }
  }
  // Every write path once: API add, batch, update, delete, then the CLI
  void writeEverything(const String& list) {
    ASSERT_TRUE(add(list, R"({"_ts":1000,"name":"a"})"));
    JsonDocument batch;
    deserializeJson(batch, R"([{"_ts":2000,"name":"b"},{"_ts":3000,"name":"c"}])");
    ASSERT_EQ(db.addRecords(list, batch.as<JsonArray>()), 2);
    ASSERT_EQ(update(list, R"({"name":"a"})", R"({"name":"a1","v":1})"), 1);
    ASSERT_EQ(db.deleteRecords(list, R"({"name":"b"})"), 1);
    const std::string db_ = "QUARKDB>db." + std::string(list.c_str());
    cli(db_ + R"(.add({"_ts":4000,"name":"d"}))");
    cli(db_ + R"(.update({ "filter" : {"name" : "d"} , "updateObj" : {"name" : "d1"} }))");
    cli(db_ + R"(.delete({"name":"c"}))");
  }
  const std::vector<std::string> kOps{"add", "add", "add", "update", "delete", "add", "update", "delete"};
};

TEST_P(CloudListTypesSync, EveryWritePathIsLoggedOffline) {
  createList("data", GetParam());
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("data"));
  writeEverything("data");
  EXPECT_EQ(opsOf("data"), kOps);
  EXPECT_EQ(seq("data"), 8);
  EXPECT_EQ(findNames("data", "{}"), (Names{"a1", "d1"}));
  auto lines = oplogLines("data");
  ASSERT_EQ(lines.size(), 8u);
  EXPECT_NE(lines[0].find(R"("doc":{"_ts":1000,"name":"a","_idx":1})"), std::string::npos) << lines[0];
  EXPECT_NE(lines[3].find(R"("sel":{"_idx":{"$in":[1]}},"doc":{"name":"a1","v":1},"n":1,"q":{"name":"a"})"), std::string::npos) << lines[3];
  EXPECT_NE(lines[4].find(R"("sel":{"_idx":{"$in":[2]}},"n":1,"q":{"name":"b"})"), std::string::npos) << lines[4];
  EXPECT_EQ(publishedCount(), 0u) << "nothing goes out while offline";
}

TEST_P(CloudListTypesSync, EveryWritePathIsPushedRightAwayOnline) {
  syncedOnline("data", GetParam());
  writeEverything("data");
  auto ops = publishedOps("data");
  ASSERT_EQ(ops.size(), kOps.size());
  for (size_t i = 0; i < ops.size(); i++) {
    EXPECT_EQ(ops[i]["op"].as<std::string>(), kOps[i]);
    EXPECT_EQ(ops[i]["seq"].as<long>(), static_cast<long>(i + 1));
    EXPECT_EQ(ops[i]["inst"].as<std::string>(), inst("data"));
    expectTsFlag(ops[i]);
  }
  std::string firstDoc;
  serializeJson(ops[0]["doc"], firstDoc);
  EXPECT_EQ(firstDoc, R"({"_ts":1000,"name":"a","_idx":1})");
  EXPECT_EQ(cloudSeq("data"), 8);
  EXPECT_EQ(pending("data"), 0);
  // The cloud acknowledges the last op: nothing is resent
  clearPublished();
  ASSERT_TRUE(cloudSends(ackJson("data", ops.back()["mid"].as<unsigned long>())));
  EXPECT_EQ(publishedCount(), 0u);
}

TEST_P(CloudListTypesSync, OfflineChangesAreReplayedInOrderOnReconnect) {
  syncedOnline("data", GetParam());
  mqtt.disconnect();
  writeEverything("data");
  clearPublished();
  ASSERT_TRUE(mqtt.connect("esp-1"));
  ASSERT_EQ(db.syncCloud(), 1);
  ASSERT_TRUE(cloudSends(statusJson("data", inst("data"), 0)));
  auto ops = publishedOps("data");
  ASSERT_EQ(ops.size(), kOps.size());
  for (size_t i = 0; i < ops.size(); i++) {
    EXPECT_EQ(ops[i]["op"].as<std::string>(), kOps[i]);
    EXPECT_EQ(ops[i]["seq"].as<long>(), static_cast<long>(i + 1));
    expectTsFlag(ops[i]);
  }
  EXPECT_EQ(state("data"), "insync");
  EXPECT_EQ(cloudSeq("data"), 8);
}

TEST_P(CloudListTypesSync, OplogRolloverIsCoveredByACompleteSnapshot) {
  config.maxOplogBytes = 100;
  syncedOnline("data", GetParam());
  mqtt.disconnect();
  writeEverything("data");
  ASSERT_LT(oplogLines("data").size(), 8u) << "the oplog rolled over";
  clearPublished();
  ASSERT_TRUE(mqtt.connect("esp-1"));
  ASSERT_EQ(db.syncCloud(), 1);
  ASSERT_TRUE(cloudSends(statusJson("data", inst("data"), 0)));
  EXPECT_TRUE(publishedOps("data").empty());
  auto docs = snapshotDocs("data");
  ASSERT_EQ(docs.size(), 2u);
  EXPECT_NE(docs[0].find("\"a1\""), std::string::npos) << docs[0];
  EXPECT_NE(docs[1].find("\"d1\""), std::string::npos) << docs[1];
  JsonDocument last = lastSnapshotChunk("data");
  EXPECT_EQ(last["seq"], 8);
  EXPECT_EQ(last["count"], 2);
  EXPECT_EQ(last["crc"].as<unsigned long>(), crcOfDocs(docs));
  expectTsFlag(last);
  EXPECT_EQ(cloudSeq("data"), 8);
}

TEST_P(CloudListTypesSync, CloudRangeRequestIsReplayedFromTheOplog) {
  syncedOnline("data", GetParam());
  writeEverything("data");
  clearPublished();
  ASSERT_TRUE(cloudSends("{\"type\":\"request\",\"list\":\"data\",\"inst\":\"" + inst("data") + "\",\"from\":4,\"to\":8}"));
  auto ops = publishedOps("data");
  ASSERT_EQ(ops.size(), 5u);
  EXPECT_EQ(ops.front()["seq"], 4);
  EXPECT_EQ(ops.front()["op"], "update");
  EXPECT_EQ(ops.back()["seq"], 8);
  expectTsFlag(ops.front());
}

TEST_P(CloudListTypesSync, DeletingTheListSendsADrop) {
  syncedOnline("data", GetParam());
  ASSERT_TRUE(add("data", R"({"_ts":1000,"name":"a"})"));
  const std::string old = inst("data");
  clearPublished();
  ASSERT_TRUE(db.deleteList("data"));
  auto ops = publishedOps("data");
  ASSERT_EQ(ops.size(), 1u);
  EXPECT_EQ(ops[0]["op"], "drop");
  EXPECT_EQ(ops[0]["inst"].as<std::string>(), old);
  EXPECT_FALSE(SPIFFS.exists(oplogPath("data").c_str()));
}

INSTANTIATE_TEST_SUITE_P(CloudListTypes, CloudListTypesSync,
                         ::testing::Values(Form::Json, Form::Compact, Form::Timestamp),
                         [](const ::testing::TestParamInfo<Form>& p) { return formName(p.param); });
