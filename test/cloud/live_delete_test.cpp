// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// Deleted lists against the real cloud, and a device's whole life in one test.
#include "live_cloud_helpers.h"

using LiveCloudDelete = LiveCloudFormTest;
using LiveCloudLifecycle = LiveCloudFormTest;

TEST_P(LiveCloudDelete, OnlineDeleteDropsTheCloudCopy) {
  String list = newList(), other = newList();
  createSynced(list, GetParam());
  createSynced(other, GetParam());
  addThree(list);
  addThree(other);
  sync({list, other});
  expectCloudMatches(list);
  clearMessages();
  ASSERT_TRUE(db.deleteList(list));
  ASSERT_EQ(sentCount("op", list), 1u);
  EXPECT_EQ(sent("op", list)[0]["op"], "drop");
  expectCloudHasNoCopy(list);
  expectCloudMatches(other);
  // the next sync confirms it and the tombstone goes
  ASSERT_EQ(db.syncCloud(), 2);
  EXPECT_TRUE(waitFor([&] { JsonDocument d; return !db.getSyncInfo(list, &d); })) << "tombstone kept";
}

TEST_P(LiveCloudDelete, OfflineDeleteIsDroppedOnReconnect) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  goOffline();
  ASSERT_TRUE(db.deleteList(list));
  reboot();
  ASSERT_EQ(goOnline(), 1);
  expectCloudHasNoCopy(list);
}

TEST_P(LiveCloudDelete, ListCreatedAgainIsNotOverwrittenByTheDeletedOne) {
  config.restoreOnMismatch = true;
  ASSERT_TRUE(enableSync());
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  const std::string deleted = inst(list);
  goOffline();
  ASSERT_TRUE(db.deleteList(list));
  createSynced(list, GetParam());
  ASSERT_TRUE(add(list, R"({"_ts":9000,"name":"fresh"})"));
  EXPECT_NE(inst(list), deleted);
  clearMessages();
  sync(list);
  EXPECT_EQ(sentCount("restore", list), 0u);
  EXPECT_EQ(findNames(list, "{}"), (Names{"fresh"}));
  expectCloudMatches(list);
}

// The answers to "query" and "queryLists" both name the deleted list
TEST_P(LiveCloudDelete, DeletedListIsNotOfferedBackAfterAReboot) {
  String list = newList(), kept = newList();
  createSynced(list, GetParam());
  createSynced(kept, GetParam());
  addThree(list);
  addThree(kept);
  sync({list, kept});
  expectCloudMatches(list);
  expectCloudMatches(kept);
  goOffline();
  ASSERT_TRUE(db.deleteList(list));
  reboot();
  clearMessages();
  ASSERT_EQ(goOnline(), 2);
  ASSERT_TRUE(waitForCloudLists());
  quiet();
  EXPECT_EQ(sentCount("restore", ""), 0u);
  EXPECT_LT(db.getRecordCount(list), 0);
  expectCloudHasNoCopy(list);
  expectCloudMatches(kept);
}

TEST_P(LiveCloudDelete, LostDropIsRepeatedOnTheNextSync) {
  String list = newList();
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  faultOnSend("op", LiveTransport::Lose);
  ASSERT_TRUE(db.deleteList(list));
  quiet();
  EXPECT_NE(cloudStatus(list).inst, "") << "the drop was lost";
  goOffline();
  ASSERT_EQ(goOnline(), 1);
  expectCloudHasNoCopy(list);
}

QUARKDB_EVERY_FORM(LiveCloudDelete);

TEST_P(LiveCloudLifecycle, FromFirstBootToDeletion) {
  String list = newList();
  // boot 1: offline writes, then the first connection
  createSynced(list, GetParam());
  addThree(list);
  sync(list);
  expectCloudMatches(list);
  // live changes
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  ASSERT_EQ(db.deleteRecords(list, R"({"name":"a"})"), 1);
  expectCloudMatches(list);
  // the connection drops, writes go on, the device reboots
  goOffline();
  ASSERT_TRUE(add(list, R"({"_ts":5000,"name":"e"})"));
  reboot();
  sync(list);
  expectCloudMatches(list);
  const Strings before = deviceDocs(list);
  // the flash is wiped and the backup comes back
  goOffline();
  SPIFFS.reset();
  reboot();
  createSynced(list, GetParam());
  sync(list);
  EXPECT_EQ(deviceDocs(list), before);
  ASSERT_EQ(update(list, R"({"name":"e"})", R"({"name":"e1"})"), 1);
  expectCloudMatches(list);
  // the list is deleted
  ASSERT_TRUE(db.deleteList(list));
  expectCloudHasNoCopy(list);
}

QUARKDB_EVERY_FORM(LiveCloudLifecycle);
