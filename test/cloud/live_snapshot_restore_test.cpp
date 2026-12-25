// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// Snapshots to and from the real cloud: chunking, integrity, automatic and
// explicit restores, and restores disturbed by the link.
#include "live_cloud_helpers.h"

using LiveCloudSnapshot = LiveCloudFormTest;
using LiveCloudRestore = LiveCloudFormTest;
using LiveCloudRestoreFaults = LiveCloudTest;

// ----------------------------------------------------- device to cloud ----

TEST_P(LiveCloudSnapshot, FirstSyncStoresTheWholeList) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  EXPECT_EQ(sentCount("op", list), 0u);
  ASSERT_EQ(sentCount("snapshot", list), 1u);
  expectCloudMatches(list);
  unsigned long mid = sent("snapshot", list)[0]["mid"].as<unsigned long>();
  EXPECT_TRUE(waitFor([&] {
    for (auto& ack : received("ack", list)) if (ack["mid"].as<unsigned long>() == mid) return true;
    return false;
  })) << "no ack for the last snapshot chunk";
}

TEST_P(LiveCloudSnapshot, ManyChunksMakeOneCopy) {
  config.maxPayloadBytes = 400;
  ASSERT_TRUE(enableSync());
  String list = newList();
  createSynced(list, GetParam());
  addMany(list, 40);
  sync(list);
  EXPECT_GT(sentCount("snapshot", list), 5u);
  expectCloudMatches(list);
}

TEST_P(LiveCloudSnapshot, EmptyListIsACopyToo) {
  String list = newList();
  createSynced(list, GetParam());
  sync(list);
  expectCloudMatches(list);
  EXPECT_EQ(cloudStatus(list).inst, inst(list));
}

TEST_P(LiveCloudSnapshot, ImportReplacesTheCloudCopy) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  const bool compact = GetParam() == Form::Compact;
  ASSERT_TRUE(db.exportList(list, "/export.dat", compact));
  addMany(list, 5);
  sync(list);
  clearMessages();
  ASSERT_TRUE(db.importList(list, "/export.dat", compact));
  EXPECT_EQ(sentCount("snapshot", list), 1u);
  EXPECT_EQ(deviceDocs(list).size(), 3u);
  expectCloudMatches(list);
  // ops go on from the imported copy
  ASSERT_TRUE(add(list, R"({"_ts":9000,"name":"after"})"));
  EXPECT_EQ(sentCount("op", list), 1u);
  expectCloudMatches(list);
}

TEST_P(LiveCloudSnapshot, InterruptedSnapshotIsSentAgain) {
  config.maxPayloadBytes = 400;
  ASSERT_TRUE(enableSync());
  String list = newList();
  createSynced(list, GetParam());
  addMany(list, 20);
  faultOnSend("snapshot", LiveTransport::Fail, 3);
  ASSERT_EQ(goOnline(), 1);
  ASSERT_TRUE(waitForState(list, "unknown"));
  goOffline();
  transport.onSend = nullptr;
  sync(list);
  expectCloudMatches(list);
}

QUARKDB_EVERY_FORM(LiveCloudSnapshot);

// The device believes the snapshot arrived; the cloud has to know better
TEST_F(LiveCloudRestoreFaults, SnapshotWithAMissingChunkIsNotCommitted) {
  config.maxPayloadBytes = 400;
  ASSERT_TRUE(enableSync());
  String list = newList();
  createSynced(list);
  addMany(list, 20);
  faultOnSend("snapshot", LiveTransport::Lose, 2);
  sync(list);
  quiet();
  goOffline();
  transport.onSend = nullptr;
  sync(list);
  expectCloudMatches(list);
}

TEST_F(LiveCloudRestoreFaults, SnapshotWithAWrongChecksumIsNotCommitted) {
  String list = newList();
  createSynced(list);
  addThree(list);
  transport.onSend = [](const JsonDocument& m, std::string& text) {
    size_t at = text.find("\"name\":\"b\"");
    if (m["type"] == "snapshot" && at != std::string::npos) text[at + 8] = 'X';
    return LiveTransport::Deliver;
  };
  sync(list);
  quiet();
  goOffline();
  transport.onSend = nullptr;
  sync(list);
  expectCloudMatches(list);
}

// ----------------------------------------------------- cloud to device ----

TEST_P(LiveCloudRestore, WipedDeviceGetsItsListBack) {
  String list = newList();
  createSynced(list, GetParam());
  addMany(list, 60);  // several inbound chunks
  sync(list);
  expectCloudMatches(list);
  const Strings before = deviceDocs(list);
  const std::string oldInst = inst(list);
  goOffline();
  SPIFFS.reset();
  reboot();
  createSynced(list, GetParam());
  ASSERT_NE(inst(list), oldInst);
  clearMessages();
  sync(list);
  EXPECT_GE(received("snapshot", list).size(), 3u);
  EXPECT_EQ(deviceDocs(list), before);
  EXPECT_EQ(inst(list), oldInst);
  EXPECT_EQ(seq(list), 60);
  EXPECT_EQ(db.isTimestampList(list), GetParam() == Form::Timestamp);
  EXPECT_EQ(SPIFFS.readRaw(listPath(list.str())).compare(0, 6, compactHeader()) == 0, GetParam() == Form::Compact);
  // and syncs on as the adopted instance
  ASSERT_TRUE(add(list, R"({"_ts":5,"name":"next"})"));
  EXPECT_EQ(sentCount("op", list), 1u);
  expectCloudMatches(list);
}

// "queryLists" / "cloudLists": a wiped device whose sketch creates nothing
TEST_P(LiveCloudRestore, WipedDeviceGetsEveryListWithoutCreatingIt) {
  String list = newList(), other = newList();
  createSynced(list, GetParam());
  createSynced(other, Form::Json);
  addThree(list);
  addMany(other, 5);
  sync({list, other});
  expectCloudMatches(list);
  expectCloudMatches(other);
  ASSERT_TRUE(waitForCloudLists());  // no report before
  advanceMillis(31000);
  ASSERT_TRUE(db.reportStatus());  // tells the cloud the types
  quiet();
  const Strings rows = deviceRows(list), otherRows = deviceRows(other);
  const std::string id = inst(list);
  goOffline();
  SPIFFS.reset();
  reboot();
  clearMessages();
  ASSERT_EQ(goOnline(), 0);
  ASSERT_TRUE(waitForCloudLists());
  for (auto& name : {list, other}) {
    ASSERT_TRUE(waitFor([&] { return db.isListSyncEnabled(name); })) << name.c_str() << " was not restored";
  }
  EXPECT_EQ(deviceRows(list), rows);
  EXPECT_EQ(deviceRows(other), otherRows);
  EXPECT_EQ(inst(list), id);
  EXPECT_EQ(db.isTimestampList(list), GetParam() == Form::Timestamp);
  EXPECT_EQ(db.isCachedListEnabled(list), GetParam() == Form::Cached);
  EXPECT_EQ(SPIFFS.readRaw(listPath(list.str())).compare(0, 6, compactHeader()) == 0, GetParam() == Form::Compact);
  ASSERT_TRUE(add(list, R"({"_ts":9000,"name":"next"})"));
  expectCloudMatches(list);
}

// The cloud returns the type dbStatus reported as "listType": a wiped device that created
// a plain list gets the list back as the type that was backed up
TEST_P(LiveCloudRestore, ListComesBackAsTheTypeThatWasBackedUp) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  ASSERT_TRUE(waitForCloudLists());  // no report before
  advanceMillis(31000);
  ASSERT_TRUE(db.reportStatus());
  const std::string type = sent("dbStatus", "").at(0)["listConfig"][0]["type"].as<std::string>();
  quiet();
  goOffline();
  SPIFFS.reset();
  reboot();
  createSynced(list, Form::Json);
  clearMessages();
  sync(list);
  auto chunks = received("snapshot", list);
  ASSERT_FALSE(chunks.empty());
  EXPECT_EQ(chunks[0]["listType"].as<std::string>(), type) << "the cloud did not return the list type";
  EXPECT_EQ(findNames(list, "{}"), (Names{"a", "b", "c"}));
  EXPECT_EQ(db.isTimestampList(list), GetParam() == Form::Timestamp);
  EXPECT_EQ(db.isCachedListEnabled(list), GetParam() == Form::Cached);
  EXPECT_EQ(SPIFFS.readRaw(listPath(list.str())).compare(0, 6, compactHeader()) == 0, GetParam() == Form::Compact);
}

TEST_P(LiveCloudRestore, LostFileIsRestoredAndLaterChangesAreKept) {
  String list = newList();
  createSynced(list, GetParam(), QUARK_RESTORE_ON_MISMATCH);
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  goOffline();
  ASSERT_TRUE(SPIFFS.remove(listPath(list.str()).c_str()));
  reboot();
  createList(list, GetParam());
  ASSERT_TRUE(info(list)["lost"].as<bool>());
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"after the loss"})"));
  sync(list);
  EXPECT_EQ(findNames(list, "{}"), (Names{"a", "b", "c", "after the loss"}));
  EXPECT_FALSE(info(list)["lost"].as<bool>());
  expectCloudMatches(list);
}

TEST_P(LiveCloudRestore, OnDemandRestoreReplacesTheLocalList) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  std::vector<std::pair<std::string, std::string>> older;
  for (auto& path : {listPath(list.str()), tsMarkerPath(list.str())}) {
    if (SPIFFS.exists(path.c_str())) older.emplace_back(path, SPIFFS.readRaw(path));
  }
  addMany(list, 2);
  expectCloudMatches(list);
  const Strings before = deviceDocs(list);
  goOffline();
  for (auto& file : older) SPIFFS.writeRaw(file.first, file.second);  // two records vanished unnoticed
  reboot();
  ASSERT_EQ(deviceDocs(list).size(), 3u);
  sync(list);
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  EXPECT_EQ(state(list), "restoring");
  ASSERT_TRUE(waitForState(list, "insync"));
  EXPECT_EQ(deviceDocs(list), before);
  expectCloudMatches(list);
}

TEST_P(LiveCloudRestore, ChangesMadeDuringARestoreAreReplayed) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  ASSERT_EQ(update(list, R"({"name":"a"})", R"({"name":"a1"})"), 1);
  ASSERT_EQ(db.deleteRecords(list, R"({"name":"b"})"), 1);
  ASSERT_TRUE(waitForState(list, "insync"));
  EXPECT_EQ(findNames(list, "{}"), (Names{"a1", "c", "d"}));
  expectCloudMatches(list);
}

TEST_P(LiveCloudRestore, WithoutPermissionTheDeviceWins) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  goOffline();
  SPIFFS.reset();
  reboot();
  createSynced(list, GetParam(), QUARK_RESTORE_NEVER);
  ASSERT_TRUE(add(list, R"({"_ts":7000,"name":"new"})"));
  clearMessages();
  sync(list);
  EXPECT_EQ(sentCount("restore", list), 0u);
  EXPECT_EQ(findNames(list, "{}"), (Names{"new"}));
  expectCloudMatches(list);
}

QUARKDB_EVERY_FORM(LiveCloudRestore);

// ------------------------------------------------- disturbed restores ----

namespace {
// A synced list of 60 records (at least 3 inbound chunks) whose restore is
// disturbed; afterwards the list must be untouched and still restorable
class LiveCloudBadRestore : public LiveCloudTest {
 protected:
  void SetUp() override {
    LiveCloudTest::SetUp();
    list = newList();
    createSynced(list);
    addMany(list, 60);
    sync(list);
    expectCloudMatches(list);
    before = deviceDocs(list);
  }
  void restoreFails() {
    ASSERT_EQ(db.restoreFromCloud(list), 1);
    ASSERT_TRUE(waitForState(list, "unknown")) << "the restore was not refused: " << state(list);
    EXPECT_EQ(deviceDocs(list), before);
    EXPECT_FALSE(SPIFFS.exists(("/__quarkdb__/" + list.str() + ".rst").c_str()));
  }
  void restoreWorks() {
    onReceive("", nullptr);
    pump(100);  // the rest of the refused snapshot
    ASSERT_EQ(db.restoreFromCloud(list), 1);
    ASSERT_TRUE(waitForState(list, "insync"));
    EXPECT_EQ(deviceDocs(list), before);
    expectCloudMatches(list);
  }
  String list;
  Strings before;
};
}  // namespace

TEST_F(LiveCloudBadRestore, DamagedDocumentIsRefused) {
  onReceive("snapshot", [](const JsonDocument&, const std::string& text) {
    std::string damaged = text;
    size_t at = damaged.find("record number 30 ");
    if (at != std::string::npos) damaged[at] = 'R';
    return Strings{damaged};
  });
  restoreFails();
  restoreWorks();
}

TEST_F(LiveCloudBadRestore, MissingChunkIsRefused) {
  onReceive("snapshot", [](const JsonDocument& m, const std::string& text) { return m["i"] == 1 ? Strings{} : Strings{text}; });
  restoreFails();
  restoreWorks();
}

TEST_F(LiveCloudBadRestore, RepeatedChunkIsRefused) {
  onReceive("snapshot", [](const JsonDocument& m, const std::string& text) { return m["i"] == 1 ? Strings{text, text} : Strings{text}; });
  restoreFails();
  restoreWorks();
}

TEST_F(LiveCloudBadRestore, SwappedChunksAreRefused) {
  std::string held;
  onReceive("snapshot", [&](const JsonDocument& m, const std::string& text) {
    if (m["i"] == 0) {
      held = text;
      return Strings{};
    }
    return m["i"] == 1 ? Strings{text, held} : Strings{text};
  });
  restoreFails();
  restoreWorks();
}

TEST_F(LiveCloudBadRestore, MoreThanMaxRestoreBytesIsRefused) {
  config.maxRestoreBytes = 500;
  ASSERT_TRUE(enableSync());
  restoreFails();
  config.maxRestoreBytes = 65536;
  ASSERT_TRUE(enableSync());
  restoreWorks();
}

TEST_F(LiveCloudBadRestore, MoreThanMaxRecordsIsRefused) {
  db.setMaxRecords(30);
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  ASSERT_TRUE(waitForState(list, "unknown"));
  db.setMaxRecords(__QUARKDB_MAX_RECORDS__);
  EXPECT_EQ(deviceDocs(list), before);
  restoreWorks();
}

TEST_F(LiveCloudBadRestore, RestoreThatNeverEndsIsAbandoned) {
  bool cut = false;
  onReceive("snapshot", [&](const JsonDocument& m, const std::string& text) {
    cut = cut || m["last"] == true;
    return m["last"] == true ? Strings{} : Strings{text};
  });
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  ASSERT_TRUE(waitFor([&] { return cut; }));
  EXPECT_EQ(state(list), "restoring");
  advanceMillis(config.restoreTimeoutMs);
  // the next change notices, asks the cloud and is pushed
  ASSERT_TRUE(add(list, R"({"name":"next"})"));
  ASSERT_TRUE(waitForState(list, "insync"));
  EXPECT_EQ(deviceDocs(list).size(), 61u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudBadRestore, OnlyTheLatestRequestIsInstalled) {
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  auto requests = sent("restore", list);
  ASSERT_EQ(requests.size(), 2u);
  ASSERT_TRUE(waitForState(list, "insync"));
  auto chunks = received("snapshot", list);
  ASSERT_FALSE(chunks.empty());
  EXPECT_EQ(chunks.back()["mid"].as<unsigned long>(), requests[1]["mid"].as<unsigned long>());
  EXPECT_EQ(deviceDocs(list), before);
  expectCloudMatches(list);
}

TEST_F(LiveCloudBadRestore, ImportCancelsAPendingRestore) {
  ASSERT_TRUE(db.exportList(list, "/export.dat", false));
  ASSERT_EQ(db.deleteRecords(list, R"({"v":{"$gt":10}})"), 50);
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  ASSERT_TRUE(db.importList(list, "/export.dat", false));
  EXPECT_NE(state(list), "restoring");
  ASSERT_TRUE(waitForState(list, "insync"));
  quiet();  // the cancelled snapshot arrives and is ignored
  EXPECT_EQ(deviceDocs(list), before);
  expectCloudMatches(list);
}

TEST_F(LiveCloudRestoreFaults, RestoreOfAListTheCloudDoesNotHoldChangesNothing) {
  String other = newList(), list = newList();
  createSynced(other);
  sync(other);  // online and subscribed
  createSynced(list);
  goOffline();
  addThree(list);
  ASSERT_TRUE(connectLive(mqtt));
  ASSERT_TRUE(mqtt.subscribe(config.subscribeTopic.c_str()));
  ASSERT_EQ(db.restoreFromCloud(list), 1);
  quiet();
  EXPECT_EQ(findNames(list, "{}"), (Names{"a", "b", "c"}));
  advanceMillis(config.restoreTimeoutMs);
  ASSERT_TRUE(add(list, R"({"name":"d"})"));
  ASSERT_TRUE(waitForState(list, "insync"));
  expectCloudMatches(list);
}
