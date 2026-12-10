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

// Load tests: large documents and many groups against the heap headroom
// check (mocked ESP heap figures) and the json path length limit.
#include "test_helpers.h"

#include <aggregate/aggregate_processor.h>
#include <utils/memory_utils.h>

#include <string>

namespace {

const double kTolerance = 0.01;

// A record of roughly `bytes` characters: the fields under test plus a
// filler string, like a document with a lot of sensor data.
std::string largeRecord(const std::string& group, int value, size_t bytes) {
  std::string head = "{\"g\":\"" + group + "\",\"v\":" + std::to_string(value) + ",\"pad\":\"";
  std::string tail = "\"}";
  std::string pad(bytes > head.size() + tail.size() ? bytes - head.size() - tail.size() : 0, 'x');
  return head + pad + tail;
}

std::string smallRecord(const std::string& group, int value) {
  return "{\"g\":\"" + group + "\",\"v\":" + std::to_string(value) + "}";
}

// Heap needed to parse a record: QuarkDB asks for twice its text size
uint32_t heapForRecord(size_t recordBytes) {
  return __QUARKDB_MIN_FREE_HEAP__ + static_cast<uint32_t>(recordBytes * 2);
}

}  // namespace

class LoadLimitsTest : public QuarkDBTest {
 protected:
  void seedRaw(const std::string& list, const std::vector<std::string>& records) {
    std::string content;
    for (const std::string& r : records) content += r + "\n";
    SPIFFS.writeRaw(listPath(list), content);
  }

  static bool has(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
  }

  std::string cli(const std::string& line) {
    Serial.reset();
    Serial.feed(line + "\n");
    db.processSerialCommand();
    return Serial.output();
  }
};

// ------------------------------------------------------ heap helpers ------

TEST(MemoryUtilsHeap, HasHeapRoomKeepsTheHeadroomFree) {
  ESP.reset();
  EXPECT_TRUE(DBMemoryUtils::hasHeapRoom(0));
  EXPECT_TRUE(DBMemoryUtils::hasHeapRoom(1000));
  ESP.setFreeHeap(__QUARKDB_MIN_FREE_HEAP__ + 1000);
  EXPECT_TRUE(DBMemoryUtils::hasHeapRoom(1000));     // exactly enough
  EXPECT_FALSE(DBMemoryUtils::hasHeapRoom(1001));    // would eat into the headroom
  ESP.setFreeHeap(__QUARKDB_MIN_FREE_HEAP__);
  EXPECT_TRUE(DBMemoryUtils::hasHeapRoom(0));
  EXPECT_FALSE(DBMemoryUtils::hasHeapRoom(1));
  ESP.setFreeHeap(__QUARKDB_MIN_FREE_HEAP__ - 1);
  EXPECT_FALSE(DBMemoryUtils::hasHeapRoom(0));
  ESP.setFreeHeap(0);
  EXPECT_FALSE(DBMemoryUtils::hasHeapRoom(0));
  ESP.reset();
}

TEST(MemoryUtilsHeap, HasHeapRoomNeedsOneBlockLargeEnough) {
  ESP.reset();
  ESP.setMaxFreeBlock(500);   // plenty in total, but fragmented
  EXPECT_TRUE(DBMemoryUtils::hasHeapRoom(500));
  EXPECT_FALSE(DBMemoryUtils::hasHeapRoom(501));
  ESP.reset();
}

TEST(MemoryUtilsHeap, HasRoomForRecordReportsTheRecordSize) {
  ESP.reset();
  Serial.reset();
  String record = String(largeRecord("a", 1, 2000).c_str());
  EXPECT_TRUE(DBMemoryUtils::hasRoomForRecord(record));
  EXPECT_EQ(Serial.output(), "");
  ESP.setFreeHeap(heapForRecord(2000) - 1);
  EXPECT_FALSE(DBMemoryUtils::hasRoomForRecord(record));
  EXPECT_NE(Serial.output().find("Not enough free memory to read a record of 2000 bytes"), std::string::npos);
  ESP.reset();
}

TEST(MemoryUtilsLimits, ValidateJsonPathLength) {
  EXPECT_FALSE(DBMemoryUtils::validateJsonPath(""));
  EXPECT_TRUE(DBMemoryUtils::validateJsonPath("a"));
  EXPECT_TRUE(DBMemoryUtils::validateJsonPath(String(std::string(__QUARKDB_MAX_JSON_PATH_LEN__, 'a').c_str())));
  EXPECT_FALSE(DBMemoryUtils::validateJsonPath(String(std::string(__QUARKDB_MAX_JSON_PATH_LEN__ + 1, 'a').c_str())));
  EXPECT_FALSE(DBMemoryUtils::validateJsonPath(String(std::string(10000, 'a').c_str())));
}

// -------------------------------------------------- large documents ------

TEST_F(LoadLimitsTest, LargeDocumentsAggregateWithEnoughHeap) {
  std::vector<std::string> records;
  long long sum = 0;
  for (int i = 0; i < 50; i++) {
    records.push_back(largeRecord(i % 2 ? "odd" : "even", i, 2000));
    sum += i;
  }
  seedRaw("big", records);
  EXPECT_NEAR(db.getAggregate("big", "{}", "v", COUNT), 50, kTolerance);
  EXPECT_NEAR(db.getAggregate("big", "{}", "v", SUM), sum, kTolerance);
  EXPECT_NEAR(db.getAggregate("big", "{}", "v", MAX), 49, kTolerance);
  EXPECT_NEAR(db.getAggregate("big", "{\"g\":\"odd\"}", "v", MIN), 1, kTolerance);
  JsonDocument result;
  ASSERT_EQ(db.getAggregateByGroup("big", "{}", "v", "g", COUNT, &result), 2);
  EXPECT_EQ(result["even"].as<int>(), 25);
  EXPECT_EQ(result["odd"].as<int>(), 25);
  EXPECT_EQ(db.getRecordCount("big"), 50);
}

TEST_F(LoadLimitsTest, LargeDocumentsAreRefusedWhenHeapIsLow) {
  seedRaw("big", {largeRecord("a", 1, 2000), largeRecord("a", 2, 2000)});
  seedRaw("tiny", {smallRecord("a", 1), smallRecord("a", 2)});
  // Room for a small record but not for a 2000 byte one
  ESP.setFreeHeap(heapForRecord(500));

  EXPECT_NEAR(db.getAggregate("tiny", "{}", "v", SUM), 3, kTolerance);
  EXPECT_NEAR(db.getAggregate("big", "{}", "v", SUM), -1, kTolerance);
  EXPECT_TRUE(has(Serial.output(), "Not enough free memory to read a record of 2000 bytes")) << Serial.output();

  double value = 7;
  EXPECT_EQ(db.getAggregate("big", "{}", "v", COUNT, &value), -1);
  EXPECT_NEAR(value, 0, kTolerance);
  JsonDocument result;
  EXPECT_EQ(db.getAggregateByGroup("big", "{}", "v", "g", SUM, &result), -1);
  EXPECT_EQ(result.size(), 0u);
  // Every list scan is protected the same way
  EXPECT_EQ(db.getRecords("big", "{}", &result), -1);
  EXPECT_EQ(db.getRecordCount("big"), -1);
  EXPECT_EQ(db.getRecords("tiny", "{}", &result), 2);
  EXPECT_EQ(db.getRecordCount("tiny"), 2);
}

TEST_F(LoadLimitsTest, RewriteIsAbortedBeforeTouchingTheListWhenHeapIsLow) {
  seedRaw("big", {largeRecord("a", 1, 2000), largeRecord("a", 2, 2000)});
  std::string before = SPIFFS.readRaw(listPath("big"));
  ESP.setFreeHeap(heapForRecord(500));
  EXPECT_EQ(update("big", "{\"v\":1}", "{\"v\":9}"), -1);
  EXPECT_EQ(db.deleteRecords("big", "{}"), -1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("big")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("big").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("big").c_str()));
  ESP.reset();
  EXPECT_EQ(db.deleteRecords("big", "{\"v\":1}"), 1);
  EXPECT_EQ(db.getRecordCount("big"), 1);
}

TEST_F(LoadLimitsTest, OneLargeRecordFailsTheWholeScanNotJustItself) {
  // A partial total would be wrong, so the scan stops with an error
  std::vector<std::string> records;
  for (int i = 0; i < 20; i++) records.push_back(smallRecord("a", 1));
  records.push_back(largeRecord("a", 1000, 3000));
  for (int i = 0; i < 20; i++) records.push_back(smallRecord("a", 1));
  seedRaw("mixed", records);
  EXPECT_NEAR(db.getAggregate("mixed", "{}", "v", SUM), 1040, kTolerance);
  ESP.setFreeHeap(heapForRecord(1000));
  EXPECT_NEAR(db.getAggregate("mixed", "{}", "v", SUM), -1, kTolerance);
  EXPECT_NEAR(db.getAggregate("mixed", "{}", "v", COUNT), -1, kTolerance);
}

TEST_F(LoadLimitsTest, FragmentedHeapIsRefusedForLargeRecords) {
  seedRaw("big", {largeRecord("a", 1, 2000)});
  seedRaw("tiny", {smallRecord("a", 1)});
  ESP.setMaxFreeBlock(1000);   // total is fine, largest block is not
  EXPECT_NEAR(db.getAggregate("tiny", "{}", "v", SUM), 1, kTolerance);
  EXPECT_NEAR(db.getAggregate("big", "{}", "v", SUM), -1, kTolerance);
  JsonDocument result;
  EXPECT_EQ(db.getRecords("big", "{}", &result), -1);
}

TEST_F(LoadLimitsTest, ScanSucceedsAgainOnceHeapIsBack) {
  seedRaw("big", {largeRecord("a", 5, 2000)});
  ESP.setFreeHeap(heapForRecord(100));
  EXPECT_NEAR(db.getAggregate("big", "{}", "v", MAX), -1, kTolerance);
  ESP.reset();
  EXPECT_NEAR(db.getAggregate("big", "{}", "v", MAX), 5, kTolerance);   // nothing sticks
}

TEST_F(LoadLimitsTest, MaxSizeRecordsAtMaxRecordCount) {
  // 300 records of about 450 bytes: the default list limits
  std::vector<std::string> records;
  for (int i = 0; i < __QUARKDB_MAX_RECORDS__; i++) records.push_back(largeRecord("g" + std::to_string(i % 10), i, 450));
  seedRaw("full", records);
  EXPECT_NEAR(db.getAggregate("full", "{}", "v", COUNT), 300, kTolerance);
  EXPECT_NEAR(db.getAggregate("full", "{}", "v", SUM), 44850, kTolerance);
  EXPECT_NEAR(db.getAggregate("full", "{}", "v", AVG), 149.5, kTolerance);
  JsonDocument result;
  ASSERT_EQ(db.getAggregateByGroup("full", "{}", "v", "g", COUNT, &result), 10);
  EXPECT_EQ(result["g0"].as<int>(), 30);
  EXPECT_EQ(result["g9"].as<int>(), 30);
  EXPECT_EQ(db.getRecords("full", "{}", &result), 300);
  EXPECT_EQ(result.size(), 300u);
}

// ------------------------------------------------------ many groups ------

TEST_F(LoadLimitsTest, GroupsAreRefusedWhenHeapIsLow) {
  std::vector<std::string> records;
  for (int i = 0; i < 100; i++) records.push_back(smallRecord("g" + std::to_string(i), i));
  seedRaw("groups", records);
  JsonDocument result;
  ASSERT_EQ(db.getAggregateByGroup("groups", "{}", "v", "g", SUM, &result), 100);

  // Records still parse (they need far less than one group node), but the
  // first group node no longer fits within the headroom
  ESP.setFreeHeap(__QUARKDB_MIN_FREE_HEAP__ + sizeof(DBAggregateGroup) - 1);
  EXPECT_EQ(db.getAggregateByGroup("groups", "{}", "v", "g", SUM, &result), -1);
  EXPECT_TRUE(has(Serial.output(), "Not enough free memory for more aggregate groups (0 so far)")) << Serial.output();
  EXPECT_EQ(result.size(), 0u);
  // The plain aggregate keeps its totals in one group node too
  EXPECT_NEAR(db.getAggregate("groups", "{}", "v", SUM), -1, kTolerance);
  EXPECT_EQ(db.getRecordCount("groups"), 100);   // no group node needed
  ESP.reset();
  ASSERT_EQ(db.getAggregateByGroup("groups", "{}", "v", "g", SUM, &result), 100);
  EXPECT_EQ(result["g99"].as<int>(), 99);
}

TEST_F(LoadLimitsTest, GroupsAreRefusedPartWayWhenHeapRunsOut) {
  std::vector<std::string> records;
  for (int i = 0; i < 100; i++) records.push_back(smallRecord("g" + std::to_string(i), i));
  seedRaw("groups", records);
  // Enough for the records and one or two group nodes, not a hundred
  ESP.setFreeHeap(__QUARKDB_MIN_FREE_HEAP__ + 2 * sizeof(DBAggregateGroup) + 10);
  DBAggregateGroups groups;
  int added = 0;
  while (groups.add(String("g") + String(added)) != nullptr) {
    added++;
    ESP.setFreeHeap(ESP.getFreeHeap() - static_cast<uint32_t>(sizeof(DBAggregateGroup) + 3));   // as the board would
  }
  EXPECT_GE(added, 1);
  EXPECT_LE(added, 2);
  EXPECT_TRUE(groups.outOfMemory());
  EXPECT_EQ(groups.size(), added);
}

TEST(AggregateGroupsHeap, AddRefusesWithoutHeadroomAndRecovers) {
  ESP.reset();
  DBAggregateGroups groups;
  ESP.setFreeHeap(__QUARKDB_MIN_FREE_HEAP__);
  EXPECT_TRUE(groups.add("a") == nullptr);
  EXPECT_TRUE(groups.outOfMemory());
  EXPECT_EQ(groups.size(), 0);
  EXPECT_TRUE(groups.find("a") == nullptr);
  ESP.reset();
  EXPECT_TRUE(groups.add("a") != nullptr);
  EXPECT_EQ(groups.size(), 1);
  EXPECT_TRUE(groups.outOfMemory());   // remembered until clear()
  groups.clear();
  EXPECT_FALSE(groups.outOfMemory());
}

TEST(AggregateGroupsHeap, AddAccountsForTheKeyLength) {
  ESP.reset();
  DBAggregateGroups groups;
  String longKey = String(std::string(200, 'k').c_str());
  ESP.setFreeHeap(__QUARKDB_MIN_FREE_HEAP__ + sizeof(DBAggregateGroup) + 50);
  EXPECT_TRUE(groups.add("short") != nullptr);
  EXPECT_TRUE(groups.add(longKey) == nullptr);
  EXPECT_TRUE(groups.outOfMemory());
  ESP.reset();
  EXPECT_TRUE(groups.add(longKey) != nullptr);
}

// ---------------------------------------------------- path length ------

TEST_F(LoadLimitsTest, ElementPathUpToTheLimitWorks) {
  std::string key(__QUARKDB_MAX_JSON_PATH_LEN__, 'k');
  seedRaw("paths", {"{\"" + key + "\":4,\"g\":\"a\"}", "{\"" + key + "\":6,\"g\":\"b\"}"});
  EXPECT_NEAR(db.getAggregate("paths", "{}", key.c_str(), SUM), 10, kTolerance);
  JsonDocument result;
  EXPECT_EQ(db.getAggregateByGroup("paths", "{}", "g", key.c_str(), COUNT, &result), 2);
  EXPECT_EQ(result["4"].as<int>(), 1);
  EXPECT_EQ(db.getAggregateByGroup("paths", "{}", key.c_str(), "g", SUM, &result), 2);
  EXPECT_EQ(result["b"].as<int>(), 6);
  // Surrounding spaces do not count
  EXPECT_NEAR(db.getAggregate("paths", "{}", ("  " + key + "  ").c_str(), SUM), 10, kTolerance);
}

TEST_F(LoadLimitsTest, ElementPathOverTheLimitIsRejected) {
  seedPeople();
  std::string tooLong(__QUARKDB_MAX_JSON_PATH_LEN__ + 1, 'k');
  std::string huge(20000, 'k');
  EXPECT_NEAR(db.getAggregate("people", "{}", tooLong.c_str(), COUNT), -1, kTolerance);
  EXPECT_TRUE(has(Serial.output(), "Aggregate element longer than 64 characters")) << Serial.output();
  EXPECT_NEAR(db.getAggregate("people", "{}", huge.c_str(), COUNT), -1, kTolerance);
  double value = 7;
  EXPECT_EQ(db.getAggregate("people", "{}", tooLong.c_str(), COUNT, &value), -1);
  EXPECT_NEAR(value, 0, kTolerance);
  JsonDocument result;
  EXPECT_EQ(db.getAggregateByGroup("people", "{}", tooLong.c_str(), "address.city", COUNT, &result), -1);
  Serial.reset();
  EXPECT_EQ(db.getAggregateByGroup("people", "{}", "age", tooLong.c_str(), COUNT, &result), -1);
  EXPECT_TRUE(has(Serial.output(), "Group by element longer than 64 characters")) << Serial.output();
  EXPECT_EQ(db.getAggregateByGroup("people", "{}", "age", huge.c_str(), COUNT, &result), -1);
  EXPECT_EQ(result.size(), 0u);
  // A path built from many short segments is measured the same way
  std::string dotted = "a";
  while (dotted.size() <= __QUARKDB_MAX_JSON_PATH_LEN__) dotted += ".a";
  EXPECT_NEAR(db.getAggregate("people", "{}", dotted.c_str(), COUNT), -1, kTolerance);
}

TEST_F(LoadLimitsTest, CliRejectsElementPathsOverTheLimit) {
  seedPeople();
  std::string atLimit(__QUARKDB_MAX_JSON_PATH_LEN__, 'k');
  std::string tooLong(__QUARKDB_MAX_JSON_PATH_LEN__ + 1, 'k');
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"" + atLimit + "\")"), "0\r\n");
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"" + tooLong + "\")"),
                  "ERROR:Aggregate element longer than 64 characters"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"age\").groupBy(\"" + tooLong + "\")"),
                  "ERROR:Group by element longer than 64 characters"));
  std::string out = cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"age\").groupBy(\"" + atLimit + "\")");
  EXPECT_TRUE(has(out, "{}")) << out;
}

TEST_F(LoadLimitsTest, CliReportsLowHeap) {
  seedRaw("big", {largeRecord("a", 1, 2000)});
  ESP.setFreeHeap(heapForRecord(100));
  std::string out = cli("QUARKDB>db.big.find({}).aggregate(\"SUM\" , \"v\")");
  EXPECT_TRUE(has(out, "Not enough free memory to read a record of 2000 bytes")) << out;
  EXPECT_TRUE(has(out, "ERROR: Error reading list->big")) << out;
  out = cli("QUARKDB>db.big.find({}).aggregate(\"SUM\" , \"v\").groupBy(\"g\")");
  EXPECT_TRUE(has(out, "ERROR: Error reading list->big")) << out;
  out = cli("QUARKDB>db.big.find({})");
  EXPECT_TRUE(has(out, "ERROR")) << out;
}
