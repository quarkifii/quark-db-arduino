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

// Tests for QuarkDB::reportStatus(), the "dbStatus" payload, chunking,
// and the cloud-side "getReport" request.
#include "cloud_test_helpers.h"

#include <MockHttpClient.h>

#include <map>
#include <string>
#include <vector>

class CloudReportStatusTest : public CloudSyncTest {
 protected:
  static std::string getReportJson(const std::string& extra = "") {
    return "{\"__quarkdb__msg__\":true,\"type\":\"getReport\"" + extra + "}";
  }

  static std::map<std::string, JsonDocument> collectListConfigs(const std::vector<JsonDocument>& chunks) {
    std::map<std::string, JsonDocument> byName;
    for (const auto& doc : chunks) {
      JsonArrayConst arr = doc["listConfig"].as<JsonArrayConst>();
      for (JsonVariantConst v : arr) {
        std::string name = v["listName"].as<std::string>();
        std::string serialized;
        serializeJson(v, serialized);
        deserializeJson(byName[name], serialized);
      }
    }
    return byName;
  }
};

TEST_F(CloudReportStatusTest, ReportStatusRequiresEnableSyncAndConnection) {
  advanceMillis(35000);
  EXPECT_FALSE(db.reportStatus());  // enableSync not called
  EXPECT_EQ(publishedCount(), 0u);

  ASSERT_TRUE(enableSync());
  advanceMillis(35000);
  EXPECT_FALSE(db.reportStatus());  // disconnected
  EXPECT_EQ(publishedCount(), 0u);

  ASSERT_TRUE(mqtt.connect("esp-1"));
  // Wait 30s from enableSync() before first periodic report
  EXPECT_TRUE(db.reportStatus());  // 35s already elapsed since enableSync()
  EXPECT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
}

TEST_F(CloudReportStatusTest, ReportStatusWaits30SecondsAndRepeatsEvery30Seconds) {
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));

  EXPECT_FALSE(db.reportStatus());
  advanceMillis(29000);
  EXPECT_FALSE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 0u);

  advanceMillis(1500);
  EXPECT_TRUE(db.reportStatus());
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));

  // Immediately calling again inside loop() does nothing until next 30s
  EXPECT_FALSE(db.reportStatus());
  advanceMillis(29000);
  EXPECT_FALSE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 1u);

  advanceMillis(1500);
  EXPECT_TRUE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 2u);
}

TEST_F(CloudReportStatusTest, ReportStatusWorksWithoutAnyListSyncEnabled) {
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(add("plain", R"({"k":"v"})"));
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));

  advanceMillis(30000);
  EXPECT_TRUE(db.reportStatus());
  ASSERT_EQ(publishedCount(), 1u);

  JsonDocument msg = message(0);
  EXPECT_EQ(msg["type"].as<std::string>(), "dbStatus");
  JsonArray lists = msg["listConfig"].as<JsonArray>();
  ASSERT_EQ(lists.size(), 1u);
  EXPECT_EQ(lists[0]["listName"].as<std::string>(), "plain");
  EXPECT_EQ(lists[0]["type"].as<std::string>(), "jsonl");
  EXPECT_EQ(lists[0]["recordCount"].as<int>(), 1);
  EXPECT_FALSE(lists[0]["isListSyncEnabled"].as<bool>());
  EXPECT_EQ(lists[0]["state"].as<int>(), 0);
  EXPECT_EQ(lists[0]["seq"].as<long>(), 0);
  EXPECT_EQ(lists[0]["cloudSeq"].as<long>(), -1);
  EXPECT_EQ(lists[0]["pending"].as<int>(), 0);
}

TEST_F(CloudReportStatusTest, ReportStatusAndGetReportWorkAfterDisableSync) {
  seedSynced("cfg");
  connectAndSync();
  ASSERT_TRUE(cloudSends(statusJson("cfg", inst("cfg"), 3)));
  db.disableSync();
  EXPECT_FALSE(db.isSyncEnabled());
  clearPublished();

  // Normal sync messages remain blocked when sync is disabled
  EXPECT_FALSE(cloudSends(statusJson("cfg", inst("cfg"), 3)));
  EXPECT_EQ(publishedCount(), 0u);

  // Periodic reportStatus() still sends after 30s
  advanceMillis(30000);
  EXPECT_TRUE(db.reportStatus());
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_TRUE(message(0)["syncConfig"]["isSyncEnabled"].is<bool>());
  EXPECT_FALSE(message(0)["syncConfig"]["isSyncEnabled"].as<bool>());

  // On-demand getReport also still works when sync is disabled
  clearPublished();
  EXPECT_TRUE(cloudSends(getReportJson()));
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_TRUE(message(0)["syncConfig"]["isSyncEnabled"].is<bool>());
  EXPECT_FALSE(message(0)["syncConfig"]["isSyncEnabled"].as<bool>());
}

TEST_F(CloudReportStatusTest, DbStatusCarriesEnvelopeStorageAndDefaultConfigs) {
  SPIFFS.setTotalBytes(524288);
  ESP.setFreeHeap(145000);
  ASSERT_TRUE(db.createList("cfg"));
  ASSERT_TRUE(add("cfg", R"({"name":"alice","age":30})"));
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));

  advanceMillis(30000);
  ASSERT_TRUE(db.reportStatus());
  ASSERT_EQ(publishedCount(), 1u);

  EXPECT_TRUE(db.isQuarkDBMessage(kOut, String(payload(0).c_str())));
  JsonDocument msg = message(0);
  EXPECT_TRUE(msg["__quarkdb__msg__"].as<bool>());
  EXPECT_EQ(msg["type"].as<std::string>(), "dbStatus");
  EXPECT_TRUE(msg["dev"].isNull());
  EXPECT_TRUE(msg["mid"].is<unsigned long>());
  EXPECT_NE(msg["mid"].as<unsigned long>(), 0u);
  EXPECT_EQ(msg["i"].as<long>(), 0);
  EXPECT_TRUE(msg["last"].as<bool>());

  JsonObject storage = msg["storage"].as<JsonObject>();
  size_t expectedUsed = SPIFFS.usedBytes();
  EXPECT_GT(expectedUsed, 0u);
  EXPECT_EQ(storage["usedSpiffs"].as<size_t>(), expectedUsed);
  EXPECT_EQ(storage["totalSpiffs"].as<size_t>(), 524288u);
  EXPECT_EQ(storage["availableSpiffs"].as<size_t>(), 524288u - expectedUsed);
  EXPECT_EQ(storage["freeHeap"].as<uint32_t>(), 145000u);

  JsonObject syncCfg = msg["syncConfig"].as<JsonObject>();
  EXPECT_TRUE(syncCfg["isSyncEnabled"].is<bool>());
  EXPECT_TRUE(syncCfg["isSyncEnabled"].as<bool>());
  EXPECT_EQ(syncCfg["maxOplogBytes"].as<size_t>(), 4096u);
  EXPECT_EQ(syncCfg["maxPayloadBytes"].as<size_t>(), 1024u);
  EXPECT_TRUE(syncCfg["restoreOnMismatch"].as<bool>());
  EXPECT_TRUE(syncCfg["forceRestore"].isNull());
  EXPECT_EQ(syncCfg["queryTimeoutMs"].as<unsigned long>(), 30000u);
  EXPECT_EQ(syncCfg["maxInboundBytes"].as<size_t>(), 1024u);
  EXPECT_EQ(syncCfg["maxRestoreBytes"].as<size_t>(), 65536u);
  EXPECT_EQ(syncCfg["restoreTimeoutMs"].as<unsigned long>(), 60000u);
  EXPECT_EQ(syncCfg["minCloudRequestIntervalMs"].as<unsigned long>(), 5000u);
  EXPECT_TRUE(syncCfg["cloudTasksEnabled"].is<bool>());
  EXPECT_FALSE(syncCfg["cloudTasksEnabled"].as<bool>());
  EXPECT_EQ(syncCfg["taskChunkBytes"].as<size_t>(), 2048u);

  JsonObject coreCfg = msg["coreConfig"].as<JsonObject>();
  EXPECT_EQ(coreCfg["maxRecord"].as<int>(), 300);
  EXPECT_EQ(coreCfg["maxRecordSize"].as<int>(), 500);
  EXPECT_EQ(coreCfg["maxListCount"].as<int>(), 100);
  EXPECT_EQ(coreCfg["maxCachedList"].as<int>(), 2);
  EXPECT_EQ(coreCfg["maxCacheRecordsSize"].as<int>(), 4096);
  EXPECT_EQ(coreCfg["filterSize"].as<int>(), 500);
  EXPECT_EQ(coreCfg["updateCmdSize"].as<int>(), 700);
}

TEST_F(CloudReportStatusTest, DbStatusReflectsModifiedSyncAndCoreConfigsIncludingCli) {
  config.maxOplogBytes = 8192;
  config.maxPayloadBytes = 2048;
  config.restoreOnMismatch = false;
  config.queryTimeoutMs = 15000;
  config.maxInboundBytes = 1536;
  config.maxRestoreBytes = 32768;
  config.restoreTimeoutMs = 45000;
  config.minCloudRequestIntervalMs = 2500;
  config.taskChunkBytes = 4096;
  MockHttpClient http;
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableCloudTasks(&http));
  db.setMaxRecords(150);
  db.setMaxRecordSize(750);
  db.setMaxListCount(42);
  db.setMaxCachedList(3);
  db.setMaxCacheRecordsSize(8192);
  ASSERT_TRUE(mqtt.connect("esp-1"));

  ASSERT_TRUE(cloudSends(getReportJson()));
  ASSERT_EQ(publishedCount(), 1u);
  JsonDocument msg = message(0);
  EXPECT_TRUE(msg["dev"].isNull());

  JsonObject syncCfg = msg["syncConfig"].as<JsonObject>();
  EXPECT_TRUE(syncCfg["isSyncEnabled"].is<bool>());
  EXPECT_TRUE(syncCfg["isSyncEnabled"].as<bool>());
  EXPECT_EQ(syncCfg["maxOplogBytes"].as<size_t>(), 8192u);
  EXPECT_EQ(syncCfg["maxPayloadBytes"].as<size_t>(), 2048u);
  EXPECT_FALSE(syncCfg["restoreOnMismatch"].as<bool>());
  EXPECT_EQ(syncCfg["queryTimeoutMs"].as<unsigned long>(), 15000u);
  EXPECT_EQ(syncCfg["maxInboundBytes"].as<size_t>(), 1536u);
  EXPECT_EQ(syncCfg["maxRestoreBytes"].as<size_t>(), 32768u);
  EXPECT_EQ(syncCfg["restoreTimeoutMs"].as<unsigned long>(), 45000u);
  EXPECT_EQ(syncCfg["minCloudRequestIntervalMs"].as<unsigned long>(), 2500u);
  EXPECT_TRUE(syncCfg["cloudTasksEnabled"].as<bool>());
  EXPECT_EQ(syncCfg["taskChunkBytes"].as<size_t>(), 4096u);

  JsonObject coreCfg = msg["coreConfig"].as<JsonObject>();
  EXPECT_EQ(coreCfg["maxRecord"].as<int>(), 150);
  EXPECT_EQ(coreCfg["maxRecordSize"].as<int>(), 750);
  EXPECT_EQ(coreCfg["maxListCount"].as<int>(), 42);
  EXPECT_EQ(coreCfg["maxCachedList"].as<int>(), 3);
  EXPECT_EQ(coreCfg["maxCacheRecordsSize"].as<int>(), 8192);

  // CLI updates to core and cache settings also propagate to coreConfig
  Serial.reset();
  Serial.feed("QUARKDB>set max_records=420\n");
  db.processSerialCommand();
  Serial.reset();
  Serial.feed("QUARKDB>set max_record_size=880\n");
  db.processSerialCommand();
  Serial.reset();
  Serial.feed("QUARKDB>set max_list_count=55\n");
  db.processSerialCommand();
  Serial.reset();
  Serial.feed("QUARKDB>db.setMaxCachedList(4)\n");
  db.processSerialCommand();
  Serial.reset();
  Serial.feed("QUARKDB>db.setMaxCacheRecordsSize(12288)\n");
  db.processSerialCommand();

  clearPublished();
  ASSERT_TRUE(cloudSends(getReportJson()));
  JsonDocument afterCli = message(0);
  EXPECT_EQ(afterCli["coreConfig"]["maxRecord"].as<int>(), 420);
  EXPECT_EQ(afterCli["coreConfig"]["maxRecordSize"].as<int>(), 880);
  EXPECT_EQ(afterCli["coreConfig"]["maxListCount"].as<int>(), 55);
  EXPECT_EQ(afterCli["coreConfig"]["maxCachedList"].as<int>(), 4);
  EXPECT_EQ(afterCli["coreConfig"]["maxCacheRecordsSize"].as<int>(), 12288);
}

TEST_F(CloudReportStatusTest, ListConfigReportsSyncedAndUnsyncedWithoutDataAndExcludesTombstones) {
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(add("plain", R"({"secret":"should-not-appear","v":1})"));
  ASSERT_TRUE(add("plain", R"({"secret":"hidden","v":2})"));

  seedSynced("cfg");
  connectAndSync();
  ASSERT_TRUE(cloudSends(statusJson("cfg", inst("cfg"), 1)));  // pushes op 2 and op 3 -> in sync, cloudSeq 3
  ASSERT_TRUE(add("cfg", R"({"name":"dave","age":40})"));
  // Wait in queried/insync state: here state=2 (insync), seq=4, cloudSeq=4; simulate offline append for pending:
  mqtt.disconnect();
  ASSERT_TRUE(add("cfg", R"({"name":"erin","age":50})"));
  ASSERT_TRUE(add("cfg", R"({"name":"frank","age":60})"));

  // Tombstone: synced list deleted while offline
  ASSERT_TRUE(db.createList("wiped"));
  ASSERT_TRUE(db.enableListSync("wiped"));
  ASSERT_TRUE(db.deleteList("wiped"));

  // Foreign file on SPIFFS must be ignored
  SPIFFS.writeRaw("/foreign.txt", "hello");

  ASSERT_TRUE(mqtt.connect("esp-1"));
  clearPublished();
  ASSERT_TRUE(cloudSends(getReportJson()));
  ASSERT_EQ(publishedCount(), 1u);

  // Verify no record data leaked into dbStatus
  EXPECT_EQ(payload(0).find("should-not-appear"), std::string::npos);
  EXPECT_EQ(payload(0).find("alice"), std::string::npos);
  EXPECT_EQ(payload(0).find("frank"), std::string::npos);

  std::vector<JsonDocument> chunks;
  chunks.push_back(message(0));
  auto byName = collectListConfigs(chunks);
  ASSERT_EQ(byName.size(), 2u);
  EXPECT_EQ(byName.count("wiped"), 0u);
  EXPECT_EQ(byName.count("foreign"), 0u);

  EXPECT_EQ(byName["plain"]["type"].as<std::string>(), "jsonl");
  EXPECT_EQ(byName["plain"]["recordCount"].as<int>(), 2);
  EXPECT_FALSE(byName["plain"]["isListSyncEnabled"].as<bool>());
  EXPECT_EQ(byName["plain"]["state"].as<int>(), 0);
  EXPECT_EQ(byName["plain"]["seq"].as<long>(), 0);
  EXPECT_EQ(byName["plain"]["cloudSeq"].as<long>(), -1);
  EXPECT_EQ(byName["plain"]["pending"].as<int>(), 0);

  EXPECT_EQ(byName["cfg"]["recordCount"].as<int>(), 6);
  EXPECT_TRUE(byName["cfg"]["isListSyncEnabled"].as<bool>());
  EXPECT_EQ(byName["cfg"]["state"].as<int>(), 2);
  EXPECT_EQ(byName["cfg"]["seq"].as<long>(), 6);
  EXPECT_EQ(byName["cfg"]["cloudSeq"].as<long>(), 4);
  EXPECT_EQ(byName["cfg"]["pending"].as<int>(), 2);
}

TEST_F(CloudReportStatusTest, ListConfigLoadsPersistedSyncStateAfterReboot) {
  seedSynced("cfg");
  reboot();
  ASSERT_TRUE(mqtt.connect("esp-1"));

  // Notice syncCloud() was not called yet after reboot; oplog state must still load
  ASSERT_TRUE(cloudSends(getReportJson()));
  ASSERT_EQ(publishedCount(), 1u);
  JsonDocument msg = message(0);
  EXPECT_EQ(msg["listConfig"].as<JsonArray>().size(), 1u);
  EXPECT_EQ(msg["listConfig"][0]["listName"].as<std::string>(), "cfg");
  EXPECT_EQ(msg["listConfig"][0]["type"].as<std::string>(), "jsonl");
  EXPECT_EQ(msg["listConfig"][0]["recordCount"].as<int>(), 3);
  EXPECT_TRUE(msg["listConfig"][0]["isListSyncEnabled"].as<bool>());
  EXPECT_EQ(msg["listConfig"][0]["state"].as<int>(), 0);
  EXPECT_EQ(msg["listConfig"][0]["seq"].as<long>(), 3);
  EXPECT_EQ(msg["listConfig"][0]["cloudSeq"].as<long>(), -1);
  EXPECT_EQ(msg["listConfig"][0]["pending"].as<int>(), 3);
}

TEST_F(CloudReportStatusTest, ListConfigReportsListTypesAcrossPlainCompactCachedAndTimestamp) {
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(db.createList("cmp", true));
  ASSERT_TRUE(db.createList("mem"));
  ASSERT_TRUE(db.enableCachedList("mem"));
  ASSERT_TRUE(db.createTimedList("ts"));

  // A second cache-enabled list that stays out of RAM due to maxCachedList=1
  // must still report type="cached" because caching is enabled for it.
  db.setMaxCachedList(1);
  ASSERT_TRUE(db.createList("mem2"));
  ASSERT_TRUE(db.enableCachedList("mem2"));
  EXPECT_TRUE(db.isCachedListEnabled("mem2"));

  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));
  ASSERT_TRUE(cloudSends(getReportJson()));
  ASSERT_GE(publishedCount(), 1u);

  std::vector<JsonDocument> chunks;
  for (size_t i = 0; i < publishedCount(); i++) {
    chunks.push_back(message(i));
  }
  auto byName = collectListConfigs(chunks);
  ASSERT_EQ(byName.size(), 5u);
  EXPECT_EQ(byName["plain"]["type"].as<std::string>(), "jsonl");
  EXPECT_EQ(byName["cmp"]["type"].as<std::string>(), "compact");
  EXPECT_EQ(byName["mem"]["type"].as<std::string>(), "cached");
  EXPECT_EQ(byName["mem2"]["type"].as<std::string>(), "cached");
  EXPECT_EQ(byName["ts"]["type"].as<std::string>(), "timestamp");

  // Persisted list types survive reboot even before any cached list is read
  reboot();
  clearPublished();
  ASSERT_TRUE(mqtt.connect("esp-1"));
  ASSERT_TRUE(cloudSends(getReportJson()));
  ASSERT_GE(publishedCount(), 1u);
  chunks.clear();
  for (size_t i = 0; i < publishedCount(); i++) {
    chunks.push_back(message(i));
  }
  byName = collectListConfigs(chunks);
  EXPECT_EQ(byName["plain"]["type"].as<std::string>(), "jsonl");
  EXPECT_EQ(byName["cmp"]["type"].as<std::string>(), "compact");
  EXPECT_EQ(byName["mem"]["type"].as<std::string>(), "cached");
  EXPECT_EQ(byName["mem2"]["type"].as<std::string>(), "cached");
  EXPECT_EQ(byName["ts"]["type"].as<std::string>(), "timestamp");
}

TEST_F(CloudReportStatusTest, GetReportTriggersImmediatelyBefore30sAndResetsTimer) {
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));

  advanceMillis(5000);
  EXPECT_FALSE(db.reportStatus());

  EXPECT_TRUE(db.isQuarkDBMessage(kIn, String(getReportJson().c_str())));
  EXPECT_TRUE(cloudSends(getReportJson()));
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));

  // 25s after getReport (30s total since enableSync): must NOT fire yet because getReport reset timer
  advanceMillis(25000);
  EXPECT_FALSE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 1u);

  // Remaining 5.5s completes 30s from getReport
  advanceMillis(5500);
  EXPECT_TRUE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 2u);
}

TEST_F(CloudReportStatusTest, GetReportRespectsTopicMaxInboundAndConnection) {
  config.maxInboundBytes = 128;
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));

  EXPECT_FALSE(db.handleMessage("devices/other/quarkdb/in", String(getReportJson().c_str())));
  EXPECT_FALSE(cloudSends(getReportJson(",\"pad\":\"" + std::string(140, 'x') + "\"")));
  EXPECT_EQ(publishedCount(), 0u);

  // Offline getReport returns false and sends nothing
  mqtt.disconnect();
  EXPECT_FALSE(cloudSends(getReportJson()));
  EXPECT_EQ(publishedCount(), 0u);

  // Online getReport on subscribeTopic succeeds and emits no "dev"
  ASSERT_TRUE(mqtt.connect("esp-1"));
  EXPECT_TRUE(cloudSends(getReportJson()));
  ASSERT_EQ(publishedCount(), 1u);
  EXPECT_TRUE(message(0)["dev"].isNull());
}

TEST_F(CloudReportStatusTest, DbStatusIsChunkedWhenExceedingPayloadLimit) {
  config.maxPayloadBytes = 800;
  ASSERT_TRUE(enableSync());
  for (int i = 0; i < 8; i++) {
    std::string name = "list_" + std::to_string(i);
    ASSERT_TRUE(db.createList(name.c_str()));
    ASSERT_TRUE(add(name.c_str(), ("{\"idx\":" + std::to_string(i) + "}").c_str()));
    if (i % 2 == 0) {
      ASSERT_TRUE(db.enableListSync(name.c_str()));
    }
  }
  ASSERT_TRUE(mqtt.connect("esp-1"));

  advanceMillis(30000);
  ASSERT_TRUE(db.reportStatus());
  ASSERT_GT(publishedCount(), 1u);

  std::vector<JsonDocument> chunks;
  std::vector<unsigned long> mids;
  for (size_t i = 0; i < publishedCount(); i++) {
    EXPECT_LE(payload(i).size(), 800u) << payload(i);
    JsonDocument doc = message(i);
    EXPECT_TRUE(doc["__quarkdb__msg__"].as<bool>());
    EXPECT_EQ(doc["type"].as<std::string>(), "dbStatus");
    EXPECT_EQ(doc["i"].as<long>(), (long)i);
    EXPECT_EQ(doc["last"].as<bool>(), i + 1 == publishedCount());
    unsigned long m = doc["mid"].as<unsigned long>();
    EXPECT_NE(m, 0u);
    for (unsigned long seen : mids) EXPECT_NE(seen, m);
    mids.push_back(m);

    if (i == 0) {
      EXPECT_TRUE(doc["storage"].is<JsonObject>());
      EXPECT_TRUE(doc["syncConfig"].is<JsonObject>());
      EXPECT_TRUE(doc["coreConfig"].is<JsonObject>());
    } else {
      EXPECT_TRUE(doc["storage"].isNull());
      EXPECT_TRUE(doc["syncConfig"].isNull());
      EXPECT_TRUE(doc["coreConfig"].isNull());
    }
    EXPECT_TRUE(doc["listConfig"].is<JsonArray>());
    chunks.push_back(std::move(doc));
  }

  auto byName = collectListConfigs(chunks);
  ASSERT_EQ(byName.size(), 8u);
  for (int i = 0; i < 8; i++) {
    std::string name = "list_" + std::to_string(i);
    ASSERT_EQ(byName.count(name), 1u);
    EXPECT_EQ(byName[name]["recordCount"].as<int>(), 1);
    EXPECT_EQ(byName[name]["isListSyncEnabled"].as<bool>(), (i % 2 == 0));
  }
}

TEST_F(CloudReportStatusTest, DbStatusChunk0HandlesSmallLimitWhereNoListFitsInFirstChunk) {
  config.maxPayloadBytes = 720;
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.createList("alpha"));
  ASSERT_TRUE(db.createList("beta"));
  ASSERT_TRUE(mqtt.connect("esp-1"));

  ASSERT_TRUE(cloudSends(getReportJson()));
  ASSERT_GE(publishedCount(), 2u);
  EXPECT_LE(payload(0).size(), 720u);
  JsonDocument msg0 = message(0);
  EXPECT_FALSE(msg0["last"].as<bool>());
  EXPECT_EQ(msg0["listConfig"].as<JsonArray>().size(), 0u);
  JsonDocument msgLast = message(publishedCount() - 1);
  EXPECT_TRUE(msgLast["last"].as<bool>());

  std::vector<JsonDocument> chunks;
  for (size_t i = 0; i < publishedCount(); i++) {
    EXPECT_LE(payload(i).size(), 720u);
    chunks.push_back(message(i));
  }
  auto byName = collectListConfigs(chunks);
  ASSERT_EQ(byName.size(), 2u);
  EXPECT_EQ(byName.count("alpha"), 1u);
  EXPECT_EQ(byName.count("beta"), 1u);
}

TEST_F(CloudReportStatusTest, PublishFailureDoesNotResetTimerAndTooSmallBufferFails) {
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));

  // Publish failure does not consume the 30s window; next call retries immediately
  mqtt.failNextPublishes(1);
  advanceMillis(30000);
  EXPECT_FALSE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 0u);
  EXPECT_TRUE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 1u);

  // Buffer smaller than chunk 0 metadata fails cleanly without publishing
  clearPublished();
  mqtt.setBufferSize(256);
  advanceMillis(30000);
  EXPECT_FALSE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 0u);
}

TEST_F(CloudReportStatusTest, SyncCoreAndListSyncChangesReportImmediatelyAndResetTimer) {
  ASSERT_TRUE(db.createList("cfg"));
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));
  // Still before first 30s report (setup phase changes did not fire early)
  EXPECT_FALSE(db.reportStatus());

  // Core config change while connected sends dbStatus immediately and resets 30s timer
  advanceMillis(10000);
  db.setMaxRecords(250);
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_EQ(message(0)["coreConfig"]["maxRecord"].as<int>(), 250);

  // Calling with the same value does not send
  clearPublished();
  db.setMaxRecords(250);
  EXPECT_EQ(publishedCount(), 0u);

  // 20s after immediate report (30s from boot): must NOT fire yet because timer reset
  advanceMillis(20000);
  EXPECT_FALSE(db.reportStatus());
  EXPECT_EQ(publishedCount(), 0u);

  // Remaining 10s triggers periodic report
  advanceMillis(10000);
  EXPECT_TRUE(db.reportStatus());
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));

  // Other coreConfig setters (including cache limits and CLI) trigger immediately
  clearPublished();
  db.setMaxRecordSize(600);
  db.setMaxListCount(50);
  db.setMaxCachedList(3);
  db.setMaxCacheRecordsSize(8192);
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus", "dbStatus", "dbStatus", "dbStatus"}));
  EXPECT_EQ(message(3)["coreConfig"]["maxRecordSize"].as<int>(), 600);
  EXPECT_EQ(message(3)["coreConfig"]["maxListCount"].as<int>(), 50);
  EXPECT_EQ(message(3)["coreConfig"]["maxCachedList"].as<int>(), 3);
  EXPECT_EQ(message(3)["coreConfig"]["maxCacheRecordsSize"].as<int>(), 8192);

  // Calling cache/core setters with unchanged values is a no-op
  clearPublished();
  db.setMaxRecordSize(600);
  db.setMaxListCount(50);
  db.setMaxCachedList(3);
  db.setMaxCacheRecordsSize(8192);
  EXPECT_EQ(publishedCount(), 0u);

  // enableCloudTasks, disableSync, and enableSync changes trigger immediately
  clearPublished();
  MockHttpClient http;
  ASSERT_TRUE(db.enableCloudTasks(&http));
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_TRUE(message(0)["syncConfig"]["cloudTasksEnabled"].as<bool>());

  clearPublished();
  ASSERT_TRUE(db.enableCloudTasks(&http));  // unchanged
  EXPECT_EQ(publishedCount(), 0u);

  clearPublished();
  db.disableSync();
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_FALSE(message(0)["syncConfig"]["isSyncEnabled"].as<bool>());

  clearPublished();
  db.disableSync();  // already disabled
  EXPECT_EQ(publishedCount(), 0u);

  // isListSyncEnabled changes even while isSyncEnabled == false
  clearPublished();
  ASSERT_TRUE(db.enableListSync("cfg"));
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_TRUE(message(0)["listConfig"][0]["isListSyncEnabled"].as<bool>());

  // Re-enabling an already-synced list (e.g. changing restore option) does not change isListSyncEnabled
  clearPublished();
  QuarkListSyncOptions opts;
  opts.restore = QUARK_RESTORE_NEVER;
  ASSERT_TRUE(db.enableListSync("cfg", opts));
  EXPECT_EQ(publishedCount(), 0u);

  clearPublished();
  ASSERT_TRUE(db.disableListSync("cfg"));
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_FALSE(message(0)["listConfig"][0]["isListSyncEnabled"].as<bool>());

  // Re-enabling sync with identical config vs changed config
  clearPublished();
  ASSERT_TRUE(enableSync());  // isSyncEnabled false -> true
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_TRUE(message(0)["syncConfig"]["isSyncEnabled"].as<bool>());

  clearPublished();
  ASSERT_TRUE(enableSync());  // unchanged
  EXPECT_EQ(publishedCount(), 0u);

  config.restoreOnMismatch = false;
  ASSERT_TRUE(enableSync());
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_FALSE(message(0)["syncConfig"]["restoreOnMismatch"].as<bool>());

  // Timer was reset by the last change: 29s later does not fire, 30s does
  clearPublished();
  advanceMillis(29000);
  EXPECT_FALSE(db.reportStatus());
  advanceMillis(1000);
  EXPECT_TRUE(db.reportStatus());
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
}

TEST_F(CloudReportStatusTest, OfflineConfigChangesAfterConnectSendImmediatelyOnReconnectEvenWhenDisabled) {
  ASSERT_TRUE(db.createList("cfg"));
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(mqtt.connect("esp-1"));
  advanceMillis(30000);
  ASSERT_TRUE(db.reportStatus());
  clearPublished();

  // Disconnect, then change coreConfig, list sync, and disableSync while offline
  mqtt.disconnect();
  db.setMaxRecords(120);
  ASSERT_TRUE(db.enableListSync("cfg"));
  db.disableSync();
  EXPECT_EQ(publishedCount(), 0u);

  // Reconnect with enableSync == false: reportStatus() sends immediately and resets 30s timer
  ASSERT_TRUE(mqtt.connect("esp-1"));
  EXPECT_TRUE(db.reportStatus());
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
  EXPECT_FALSE(message(0)["syncConfig"]["isSyncEnabled"].as<bool>());
  EXPECT_EQ(message(0)["coreConfig"]["maxRecord"].as<int>(), 120);
  EXPECT_TRUE(message(0)["listConfig"][0]["isListSyncEnabled"].as<bool>());

  clearPublished();
  advanceMillis(29000);
  EXPECT_FALSE(db.reportStatus());
  advanceMillis(1000);
  EXPECT_TRUE(db.reportStatus());
  ASSERT_EQ(types(), (std::vector<std::string>{"dbStatus"}));
}
