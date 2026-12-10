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

// Timestamp enabled lists: createTimedList(name), "_ts" validation, sorted
// and de-duplicated storage, ordered reads and time range queries.
#include "test_helpers.h"
#include "cloud_test_helpers.h"

#include <algorithm>
#include <climits>
#include <iterator>
#include <map>
#include <string>
#include <vector>

class TimestampListTest : public QuarkDBTest {
 protected:
  // Epoch milliseconds around 2026-11-01 and a one second step
  static constexpr long long T0 = 1793640967000LL;
  static constexpr long long STEP = 1000;

  static long long at(int i) { return T0 + i * STEP; }

  // Adds a record {"_ts": ts, "id": id[, "v": v]} to a timestamp list
  bool addTs(const String& list, long long ts, const char* id, int v = 0) {
    JsonDocument doc;
    doc["_ts"] = ts;
    doc["id"] = id;
    doc["v"] = v;
    return db.addRecord(list, doc.as<JsonObject>());
  }

  // Creates a timestamp list and adds five readings in the given "_ts" order
  void seedSeries(const String& list = "series", std::vector<int> order = {0, 1, 2, 3, 4}) {
    ASSERT_TRUE(db.createTimedList(list));
    const char* ids[] = {"r0", "r1", "r2", "r3", "r4"};
    for (int i : order) ASSERT_TRUE(addTs(list, at(i), ids[i], i * 10));
  }

  static std::vector<long long> stamps(JsonDocument& result) {
    std::vector<long long> out;
    for (JsonVariant v : result.as<JsonArray>()) out.push_back(v["_ts"].as<long long>());
    return out;
  }

  static std::vector<std::string> ids(JsonDocument& result) {
    std::vector<std::string> out;
    for (JsonVariant v : result.as<JsonArray>()) out.push_back(v["id"].as<std::string>());
    return out;
  }

  std::vector<std::string> findIds(const String& list, const String& selector, int* count = nullptr) {
    JsonDocument result;
    int n = db.getRecords(list, selector, &result);
    if (count) *count = n;
    return ids(result);
  }

  std::vector<std::string> rangeIds(const String& list, long long start, long long end, bool ascending,
                                    const String& selector = "{}", int* count = nullptr) {
    JsonDocument result;
    int n = db.getRecords(list, selector, start, end, ascending, &result);
    if (count) *count = n;
    return ids(result);
  }

  static bool sortedAscending(const std::vector<long long>& v) {
    for (size_t i = 1; i < v.size(); i++)
      if (v[i - 1] >= v[i]) return false;
    return true;
  }

  // Every line of the list file as stored, in order
  static std::vector<std::string> lines(const std::string& list) {
    std::vector<std::string> out;
    std::string raw = SPIFFS.readRaw(listPath(list));
    size_t from = 0;
    while (from < raw.size()) {
      size_t nl = raw.find('\n', from);
      if (nl == std::string::npos) nl = raw.size();
      std::string line = raw.substr(from, nl - from);
      while (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty()) out.push_back(line);
      from = nl + 1;
    }
    return out;
  }
};

using Ids = std::vector<std::string>;
using Stamps = std::vector<long long>;

// ------------------------------------------------------------- create -----

TEST_F(TimestampListTest, CreateTimestampListWritesMarkerNextToListFile) {
  EXPECT_TRUE(db.createTimedList("series"));
  EXPECT_TRUE(SPIFFS.exists(listPath("series").c_str()));
  EXPECT_TRUE(SPIFFS.exists(tsMarkerPath("series").c_str()));
  EXPECT_TRUE(db.isTimestampList("series"));
  EXPECT_EQ(db.getRecordCount("series"), 0);
}

TEST_F(TimestampListTest, DefaultCreateIsNotTimestampEnabled) {
  EXPECT_TRUE(db.createList("plain"));
  EXPECT_FALSE(SPIFFS.exists(tsMarkerPath("plain").c_str()));
  EXPECT_FALSE(db.isTimestampList("plain"));
  EXPECT_TRUE(db.createList("plain2", false));
  EXPECT_FALSE(db.isTimestampList("plain2"));
  EXPECT_TRUE(db.createList("compact", true));
  EXPECT_FALSE(db.isTimestampList("compact"));
  EXPECT_FALSE(SPIFFS.exists(tsMarkerPath("compact").c_str()));
}

TEST_F(TimestampListTest, IsTimestampListIsFalseForMissingOrInvalidList) {
  EXPECT_FALSE(db.isTimestampList("ghost"));
  EXPECT_FALSE(db.isTimestampList("bad name"));
  // a marker alone (left by an interrupted create) is not a list
  SPIFFS.writeRaw(tsMarkerPath("orphan"), "");
  EXPECT_FALSE(db.isTimestampList("orphan"));
}

TEST_F(TimestampListTest, CreateRejectsDuplicateEvenAcrossKinds) {
  ASSERT_TRUE(db.createTimedList("series"));
  EXPECT_FALSE(db.createList("series"));
  EXPECT_FALSE(db.createList("series", true));
  EXPECT_FALSE(db.createTimedList("series"));
  EXPECT_TRUE(db.isTimestampList("series"));
  ASSERT_TRUE(db.createList("plain"));
  EXPECT_FALSE(db.createTimedList("plain"));
  EXPECT_FALSE(db.isTimestampList("plain"));
  ASSERT_TRUE(db.createList("compact", true));
  EXPECT_FALSE(db.createTimedList("compact"));
  EXPECT_FALSE(db.isTimestampList("compact"));
}

TEST_F(TimestampListTest, CreateUsesMaximumNameLengthWithMarker) {
  ASSERT_TRUE(db.createTimedList("abcdefghijkl"));
  EXPECT_LE(tsMarkerPath("abcdefghijkl").size(), fs::MockFS::kMaxPathLen);
  EXPECT_TRUE(db.isTimestampList("abcdefghijkl"));
  EXPECT_TRUE(addTs("abcdefghijkl", at(0), "a"));
  EXPECT_TRUE(db.deleteList("abcdefghijkl"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(TimestampListTest, CreateFailsCleanlyWhenFilesCannotBeOpened) {
  SPIFFS.failOpen("w");
  EXPECT_FALSE(db.createTimedList("series"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(TimestampListTest, StaleMarkerDoesNotLeakIntoNewPlainList) {
  // Power was lost after the marker was written but before the data file
  SPIFFS.writeRaw(tsMarkerPath("series"), "");
  ASSERT_TRUE(db.createList("series"));
  EXPECT_FALSE(db.isTimestampList("series"));
  EXPECT_FALSE(SPIFFS.exists(tsMarkerPath("series").c_str()));
  EXPECT_TRUE(add("series", R"({"x":1})"));  // no "_ts" needed
}

TEST_F(TimestampListTest, StaleMarkerIsReusedByNewTimestampList) {
  SPIFFS.writeRaw(tsMarkerPath("series"), "");
  ASSERT_TRUE(db.createTimedList("series"));
  EXPECT_TRUE(db.isTimestampList("series"));
}

// ------------------------------------------------------------- delete -----

TEST_F(TimestampListTest, DeleteListRemovesMarker) {
  seedSeries();
  EXPECT_TRUE(db.deleteList("series"));
  EXPECT_FALSE(SPIFFS.exists(listPath("series").c_str()));
  EXPECT_FALSE(SPIFFS.exists(tsMarkerPath("series").c_str()));
  EXPECT_TRUE(SPIFFS.paths().empty());
  EXPECT_FALSE(db.isTimestampList("series"));
  // recreated as a plain list it stays plain
  ASSERT_TRUE(db.createList("series"));
  EXPECT_FALSE(db.isTimestampList("series"));
}

TEST_F(TimestampListTest, DeleteListOnlyAffectsThatListsMarker) {
  ASSERT_TRUE(db.createTimedList("one"));
  ASSERT_TRUE(db.createTimedList("two"));
  EXPECT_TRUE(db.deleteList("one"));
  EXPECT_TRUE(db.isTimestampList("two"));
}

// ----------------------------------------------------- add validation -----

TEST_F(TimestampListTest, AddRequiresRootTimestamp) {
  ASSERT_TRUE(db.createTimedList("series"));
  EXPECT_FALSE(add("series", R"({"id":"x"})"));
  EXPECT_FALSE(add("series", R"({"nested":{"_ts":1793640967000},"id":"x"})"));
  EXPECT_EQ(db.getRecordCount("series"), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), "");
  EXPECT_NE(Serial.output().find("needs a valid \"_ts\""), std::string::npos) << Serial.output();
}

TEST_F(TimestampListTest, AddRejectsInvalidTimestampFormats) {
  ASSERT_TRUE(db.createTimedList("series"));
  EXPECT_FALSE(add("series", R"({"_ts":"1793640967000","id":"string"})"));
  EXPECT_FALSE(add("series", R"({"_ts":1793640967000.5,"id":"float"})"));
  EXPECT_FALSE(add("series", R"({"_ts":1.793640967e12,"id":"exponent"})"));
  EXPECT_FALSE(add("series", R"({"_ts":true,"id":"bool"})"));
  EXPECT_FALSE(add("series", R"({"_ts":null,"id":"null"})"));
  EXPECT_FALSE(add("series", R"({"_ts":-1,"id":"negative"})"));
  EXPECT_FALSE(add("series", R"({"_ts":[1793640967000],"id":"array"})"));
  EXPECT_FALSE(add("series", R"({"_ts":{"ms":1793640967000},"id":"object"})"));
  EXPECT_FALSE(add("series", R"({"_ts":9007199254740992,"id":"too big"})"));    // 2^53
  EXPECT_FALSE(add("series", R"({"_ts":99999999999999999999,"id":"overflow"})"));
  EXPECT_EQ(db.getRecordCount("series"), 0);
}

TEST_F(TimestampListTest, AddRejectsRecordWithOnlyTimestamp) {
  ASSERT_TRUE(db.createTimedList("series"));
  EXPECT_FALSE(add("series", R"({"_ts":1793640967000})"));
  EXPECT_NE(Serial.output().find("needs at least one field besides \"_ts\""), std::string::npos) << Serial.output();
  EXPECT_EQ(db.getRecordCount("series"), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), "");
  // any other field, even null, makes it a record
  EXPECT_TRUE(add("series", R"({"_ts":1793640967000,"v":null})"));
  EXPECT_EQ(db.getRecordCount("series"), 1);
  // a "_ts"-only record cannot replace a stored one either
  EXPECT_FALSE(add("series", R"({"_ts":1793640967000})"));
  JsonDocument result;
  ASSERT_EQ(db.getRecords("series", "{}", &result), 1);
  EXPECT_TRUE(result[0]["v"].isNull());
  EXPECT_EQ(result[0].size(), 2u);
}

TEST_F(TimestampListTest, BatchSkipsRecordsWithOnlyTimestamp) {
  ASSERT_TRUE(db.createTimedList("series"));
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(0)) + "},{\"_ts\":" + String(at(1)) + ",\"id\":\"r1\"},{\"_ts\":" + String(at(2)) + "}]");
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r1"}));
}

TEST_F(TimestampListTest, StoredLinesWithOnlyTimestampAreNotRecords) {
  ASSERT_TRUE(db.createTimedList("series"));
  SPIFFS.writeRaw(listPath("series"),
                  "{\"_ts\":1793640966000}\r\n"
                  "{\"_ts\":1793640967000,\"id\":\"ok1\"}\r\n"
                  "{ \"_ts\" : 1793640968000 }\r\n"
                  "{\"_ts\":1793640969000,\"id\":\"ok2\"}\r\n");
  EXPECT_EQ(db.getRecordCount("series"), 2);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"ok1", "ok2"}));
  EXPECT_EQ(rangeIds("series", 0, QUARKDB_TS_OPEN_END, false), (Ids{"ok2", "ok1"}));
  ASSERT_EQ(db.deleteRecords("series", R"({"id":"ok1"})"), 1);  // the rewrite drops them
  EXPECT_EQ(lines("series"), (std::vector<std::string>{"{\"_ts\":1793640969000,\"id\":\"ok2\"}"}));
}

TEST_F(TimestampListTest, AddAcceptsBoundaryTimestamps) {
  ASSERT_TRUE(db.createTimedList("series"));
  EXPECT_TRUE(add("series", R"({"_ts":0,"id":"epoch"})"));
  EXPECT_TRUE(add("series", R"({"_ts":9007199254740991,"id":"max"})"));  // 2^53 - 1
  EXPECT_TRUE(add("series", R"({"_ts":1793640967000,"id":"now"})"));
  EXPECT_EQ(db.getRecordCount("series"), 3);
  JsonDocument result;
  ASSERT_EQ(db.getRecords("series", "{}", &result), 3);
  EXPECT_EQ(stamps(result), (Stamps{0, 1793640967000LL, 9007199254740991LL}));
  EXPECT_EQ(ids(result), (Ids{"epoch", "now", "max"}));
}

TEST_F(TimestampListTest, AddRecordTakesApiIntegerTypes) {
  ASSERT_TRUE(db.createTimedList("series"));
  JsonDocument doc;
  doc["_ts"] = 1793640967000LL;  // long long
  doc["id"] = "ll";
  EXPECT_TRUE(db.addRecord("series", doc.as<JsonObject>()));
  doc["_ts"] = (unsigned long long)1793640967001ULL;
  doc["id"] = "ull";
  EXPECT_TRUE(db.addRecord("series", doc.as<JsonObject>()));
  doc["_ts"] = (int)5;
  doc["id"] = "int";
  EXPECT_TRUE(db.addRecord("series", doc.as<JsonObject>()));
  doc["_ts"] = (float)7.0f;  // floats are never a valid "_ts"
  doc["id"] = "float";
  EXPECT_FALSE(db.addRecord("series", doc.as<JsonObject>()));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"int", "ll", "ull"}));
}

TEST_F(TimestampListTest, PlainListStillAcceptsRecordsWithoutTimestamp) {
  ASSERT_TRUE(db.createList("plain"));
  EXPECT_TRUE(add("plain", R"({"id":"a"})"));
  EXPECT_TRUE(add("plain", R"({"_ts":"not validated here","id":"b"})"));
  EXPECT_EQ(findIds("plain", "{}"), (Ids{"a", "b"}));
}

// --------------------------------------------------------- storage --------

TEST_F(TimestampListTest, InOrderAddsAppendWithTimestampFirst) {
  ASSERT_TRUE(db.createTimedList("series"));
  JsonDocument doc;
  doc["id"] = "r0";
  doc["v"] = 1;
  doc["_ts"] = at(0);  // not the first key in the document
  ASSERT_TRUE(db.addRecord("series", doc.as<JsonObject>()));
  ASSERT_TRUE(addTs("series", at(1), "r1", 2));
  EXPECT_EQ(lines("series"), (std::vector<std::string>{
      "{\"_ts\":1793640967000,\"id\":\"r0\",\"v\":1}",
      "{\"_ts\":1793640968000,\"id\":\"r1\",\"v\":2}"}));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("series").c_str()));
}

TEST_F(TimestampListTest, OutOfOrderAddsKeepFileSorted) {
  seedSeries("series", {3, 0, 4, 1, 2});
  std::vector<std::string> stored = lines("series");
  ASSERT_EQ(stored.size(), 5u);
  for (int i = 0; i < 5; i++) {
    EXPECT_EQ(stored[i].rfind("{\"_ts\":" + std::to_string(at(i)) + ",", 0), 0u) << stored[i];
  }
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("series").c_str()));
}

TEST_F(TimestampListTest, InsertBeforeFirstAndBetweenRecords) {
  ASSERT_TRUE(db.createTimedList("series"));
  ASSERT_TRUE(addTs("series", at(2), "r2"));
  ASSERT_TRUE(addTs("series", at(4), "r4"));
  ASSERT_TRUE(addTs("series", at(0), "r0"));  // before everything
  ASSERT_TRUE(addTs("series", at(3), "r3"));  // in between
  ASSERT_TRUE(addTs("series", at(1), "r1"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4"}));
  EXPECT_EQ(db.getRecordCount("series"), 5);
}

TEST_F(TimestampListTest, SameTimestampReplacesExistingRecord) {
  seedSeries();
  EXPECT_TRUE(addTs("series", at(2), "r2-new", 99));
  EXPECT_EQ(db.getRecordCount("series"), 5);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2-new", "r3", "r4"}));
  JsonDocument result;
  ASSERT_EQ(db.getRecords("series", R"({"_ts":1793640969000})", &result), 1);
  EXPECT_EQ(result[0]["v"], 99);
}

TEST_F(TimestampListTest, SameTimestampAsNewestReplacesLastRecord) {
  seedSeries();
  EXPECT_TRUE(addTs("series", at(4), "r4-new"));
  EXPECT_EQ(db.getRecordCount("series"), 5);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4-new"}));
}

TEST_F(TimestampListTest, SameTimestampAsOldestReplacesFirstRecord) {
  seedSeries();
  EXPECT_TRUE(addTs("series", at(0), "r0-new"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0-new", "r1", "r2", "r3", "r4"}));
}

TEST_F(TimestampListTest, SingleRecordListReplacement) {
  ASSERT_TRUE(db.createTimedList("series"));
  ASSERT_TRUE(addTs("series", at(0), "first"));
  ASSERT_TRUE(addTs("series", at(0), "second"));
  EXPECT_EQ(db.getRecordCount("series"), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"second"}));
}

TEST_F(TimestampListTest, TimestampsNeverDuplicateAfterManyOperations) {
  ASSERT_TRUE(db.createTimedList("series"));
  int seq[] = {5, 3, 9, 3, 1, 9, 9, 7, 0, 5, 12, 2, 12};
  for (int s : seq) ASSERT_TRUE(addTs("series", at(s), "x", s));
  JsonDocument result;
  ASSERT_EQ(db.getRecords("series", "{}", &result), 8);
  EXPECT_EQ(stamps(result), (Stamps{at(0), at(1), at(2), at(3), at(5), at(7), at(9), at(12)}));
  EXPECT_EQ(db.getRecordCount("series"), 8);
  EXPECT_EQ(lines("series").size(), 8u);
}

TEST_F(TimestampListTest, AddFailsWhenRewriteCannotOpenTempFile) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  SPIFFS.failOpen("w");
  EXPECT_FALSE(addTs("series", at(0) - STEP, "older"));  // needs a rewrite
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
}

TEST_F(TimestampListTest, AddFailsWhenAppendCannotOpenFile) {
  seedSeries();
  SPIFFS.failOpen("a");
  EXPECT_FALSE(addTs("series", at(5), "newer"));
  EXPECT_EQ(db.getRecordCount("series"), 5);
}

TEST_F(TimestampListTest, AppendAfterTornLineStartsOnNewLine) {
  seedSeries();
  SPIFFS.writeRaw(listPath("series"), SPIFFS.readRaw(listPath("series")) + "{\"_ts\":1793640999");
  ASSERT_TRUE(addTs("series", at(5), "r5"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4", "r5"}));
  EXPECT_EQ(db.getRecordCount("series"), 6);
}

TEST_F(TimestampListTest, RewriteDropsTornAndForeignLines) {
  seedSeries();
  std::string raw = SPIFFS.readRaw(listPath("series"));
  SPIFFS.writeRaw(listPath("series"), "{\"id\":\"no-ts\"}\r\n" + raw + "{\"_ts\":17936");
  ASSERT_TRUE(addTs("series", at(0) - STEP, "older"));  // forces a rewrite
  std::vector<std::string> stored = lines("series");
  ASSERT_EQ(stored.size(), 6u);
  EXPECT_EQ(stored[0].rfind("{\"_ts\":" + std::to_string(at(0) - STEP) + ",", 0), 0u);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"older", "r0", "r1", "r2", "r3", "r4"}));
}

TEST_F(TimestampListTest, NewestTimestampIsFoundWhenTailHoldsOversizedRecords) {
  // Records far bigger than the configured max record size still sort
  db.setMaxRecordSize(40);
  ASSERT_TRUE(db.createTimedList("series"));
  std::string big(600, 'x');
  for (int i = 0; i < 3; i++) {
    JsonDocument doc;
    doc["_ts"] = at(i);
    doc["id"] = std::string("r") + std::to_string(i);
    doc["pad"] = big;
    ASSERT_TRUE(db.addRecord("series", doc.as<JsonObject>()));
  }
  ASSERT_TRUE(addTs("series", at(1) + 1, "between"));
  ASSERT_TRUE(addTs("series", at(3), "newest"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "between", "r2", "newest"}));
}

// ----------------------------------------------------------- reads --------

TEST_F(TimestampListTest, GetRecordsReturnsTimestampOrderNotInsertionOrder) {
  seedSeries("series", {4, 2, 0, 3, 1});
  int count = 0;
  EXPECT_EQ(findIds("series", "{}", &count), (Ids{"r0", "r1", "r2", "r3", "r4"}));
  EXPECT_EQ(count, 5);
  JsonDocument result;
  db.getRecords("series", "{}", &result);
  EXPECT_TRUE(sortedAscending(stamps(result)));
}

TEST_F(TimestampListTest, PlainListKeepsInsertionOrder) {
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(add("plain", R"({"_ts":3,"id":"c"})"));
  ASSERT_TRUE(add("plain", R"({"_ts":1,"id":"a"})"));
  ASSERT_TRUE(add("plain", R"({"_ts":2,"id":"b"})"));
  EXPECT_EQ(findIds("plain", "{}"), (Ids{"c", "a", "b"}));
}

TEST_F(TimestampListTest, GetRecordsWithFilterKeepsTimestampOrder) {
  seedSeries("series", {4, 2, 0, 3, 1});
  EXPECT_EQ(findIds("series", R"({"v":{"$gte":20}})"), (Ids{"r2", "r3", "r4"}));
}

TEST_F(TimestampListTest, GetRecordsLimitReturnsOldestRecords) {
  seedSeries("series", {4, 2, 0, 3, 1});
  JsonDocument result;
  EXPECT_EQ(db.getRecords("series", "{}", &result, 2), 5);
  EXPECT_EQ(ids(result), (Ids{"r0", "r1"}));
}

TEST_F(TimestampListTest, TimestampEqualityFilterIsExact) {
  ASSERT_TRUE(db.createTimedList("series"));
  ASSERT_TRUE(addTs("series", T0, "a"));
  ASSERT_TRUE(addTs("series", T0 + 1, "b"));  // 1 ms apart: float would merge these
  ASSERT_TRUE(addTs("series", T0 + 2, "c"));
  EXPECT_EQ(findIds("series", "{\"_ts\":" + String(T0 + 1) + "}"), (Ids{"b"}));
  EXPECT_EQ(findIds("series", "{\"_ts\":{\"$gt\":" + String(T0) + ",\"$lt\":" + String(T0 + 2) + "}}"), (Ids{"b"}));
  EXPECT_EQ(findIds("series", "{\"_ts\":{\"$gte\":" + String(T0 + 2) + "}}"), (Ids{"c"}));
}

TEST_F(TimestampListTest, ReadsSkipLinesWithoutValidTimestamp) {
  ASSERT_TRUE(db.createTimedList("series"));
  SPIFFS.writeRaw(listPath("series"),
                  "{\"id\":\"no-ts\"}\r\n"
                  "{\"_ts\":1793640967000,\"id\":\"ok1\"}\r\n"
                  "{\"_ts\":\"bad\",\"id\":\"string-ts\"}\r\n"
                  "{broken\r\n"
                  "{\"_ts\":1793640968000,\"id\":\"ok2\"}\r\n");
  EXPECT_EQ(findIds("series", "{}"), (Ids{"ok1", "ok2"}));
  EXPECT_EQ(db.getRecordCount("series"), 2);
  EXPECT_EQ(rangeIds("series", 0, QUARKDB_TS_OPEN_END, false), (Ids{"ok2", "ok1"}));
}

TEST_F(TimestampListTest, HandWrittenLinesWithTimestampNotFirstStillWork) {
  ASSERT_TRUE(db.createTimedList("series"));
  SPIFFS.writeRaw(listPath("series"),
                  "{ \"id\" : \"a\" , \"_ts\" : 1793640967000 }\n"
                  "{\"id\":\"b\",\"_ts\":1793640968000}\n");
  EXPECT_EQ(findIds("series", "{}"), (Ids{"a", "b"}));
  EXPECT_EQ(db.getRecordCount("series"), 2);
  EXPECT_EQ(rangeIds("series", 1793640967000LL, 1793640968001LL, true), (Ids{"b"}));
  ASSERT_TRUE(addTs("series", 1793640967500LL, "mid"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"a", "mid", "b"}));
}

// ----------------------------------------------------------- range --------

TEST_F(TimestampListTest, RangeIsExclusiveOnBothEnds) {
  seedSeries();
  EXPECT_EQ(rangeIds("series", at(1), at(3), true), (Ids{"r2"}));
  EXPECT_EQ(rangeIds("series", at(1) - 1, at(3) + 1, true), (Ids{"r1", "r2", "r3"}));
  EXPECT_EQ(rangeIds("series", at(0) - 1, at(4) + 1, true), (Ids{"r0", "r1", "r2", "r3", "r4"}));
  EXPECT_EQ(rangeIds("series", at(0), at(4), true), (Ids{"r1", "r2", "r3"}));
}

TEST_F(TimestampListTest, RangeAscendingAndDescending) {
  seedSeries("series", {3, 1, 4, 0, 2});
  int count = 0;
  EXPECT_EQ(rangeIds("series", at(0), at(4) + 1, true, "{}", &count), (Ids{"r1", "r2", "r3", "r4"}));
  EXPECT_EQ(count, 4);
  EXPECT_EQ(rangeIds("series", at(0), at(4) + 1, false, "{}", &count), (Ids{"r4", "r3", "r2", "r1"}));
  EXPECT_EQ(count, 4);
}

TEST_F(TimestampListTest, RangeWithSelector) {
  seedSeries();
  EXPECT_EQ(rangeIds("series", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, true, R"({"v":{"$gt":5}})"),
            (Ids{"r1", "r2", "r3", "r4"}));
  EXPECT_EQ(rangeIds("series", at(1), QUARKDB_TS_OPEN_END, false, R"({"v":{"$lt":40}})"), (Ids{"r3", "r2"}));
  EXPECT_EQ(rangeIds("series", at(1), QUARKDB_TS_OPEN_END, false, R"({"id":"r0"})"), Ids{});
}

TEST_F(TimestampListTest, RangeEmptyResults) {
  seedSeries();
  int count = -5;
  EXPECT_EQ(rangeIds("series", at(1), at(2), true, "{}", &count), Ids{});  // nothing strictly between
  EXPECT_EQ(count, 0);
  EXPECT_EQ(rangeIds("series", at(2), at(2), true, "{}", &count), Ids{});  // empty interval
  EXPECT_EQ(count, 0);
  EXPECT_EQ(rangeIds("series", at(3), at(1), true, "{}", &count), Ids{});  // reversed interval
  EXPECT_EQ(count, 0);
  EXPECT_EQ(rangeIds("series", at(4), QUARKDB_TS_OPEN_END, true, "{}", &count), Ids{});  // after newest
  EXPECT_EQ(count, 0);
  EXPECT_EQ(rangeIds("series", QUARKDB_TS_OPEN_START, at(0), false, "{}", &count), Ids{});  // before oldest
  EXPECT_EQ(count, 0);
  JsonDocument result;
  EXPECT_EQ(db.getRecords("series", "{}", at(1), at(2), true, &result), 0);
  ASSERT_TRUE(result.is<JsonArray>());
  EXPECT_EQ(result.size(), 0u);
}

TEST_F(TimestampListTest, RangeOnEmptyList) {
  ASSERT_TRUE(db.createTimedList("series"));
  JsonDocument result;
  EXPECT_EQ(db.getRecords("series", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &result), 0);
  ASSERT_TRUE(result.is<JsonArray>());
  EXPECT_EQ(result.size(), 0u);
}

TEST_F(TimestampListTest, RangeOpenBoundsCoverEveryValidTimestamp) {
  ASSERT_TRUE(db.createTimedList("series"));
  ASSERT_TRUE(add("series", R"({"_ts":0,"id":"min"})"));
  ASSERT_TRUE(add("series", R"({"_ts":9007199254740991,"id":"max"})"));
  EXPECT_EQ(rangeIds("series", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, true), (Ids{"min", "max"}));
  EXPECT_EQ(rangeIds("series", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false), (Ids{"max", "min"}));
  EXPECT_EQ(rangeIds("series", LLONG_MIN, LLONG_MAX, false), (Ids{"max", "min"}));
}

TEST_F(TimestampListTest, RangeLimitReturnsNewestFirstWhenDescending) {
  seedSeries();
  JsonDocument result;
  EXPECT_EQ(db.getRecords("series", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &result, 2), 5);
  EXPECT_EQ(ids(result), (Ids{"r4", "r3"}));
  EXPECT_EQ(db.getRecords("series", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, true, &result, 2), 5);
  EXPECT_EQ(ids(result), (Ids{"r0", "r1"}));
  EXPECT_EQ(db.getRecords("series", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &result, 0), 5);
  EXPECT_EQ(result.size(), 0u);
}

TEST_F(TimestampListTest, RangeDefaultLimitIsMaxRecords) {
  seedSeries();
  db.setMaxRecords(3);
  JsonDocument result;
  EXPECT_EQ(db.getRecords("series", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &result), 5);
  EXPECT_EQ(ids(result), (Ids{"r4", "r3", "r2"}));
}

TEST_F(TimestampListTest, RangeFailsOnPlainList) {
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(add("plain", R"({"_ts":5,"id":"a"})"));
  JsonDocument result;
  EXPECT_EQ(db.getRecords("plain", "{}", 0, 10, true, &result), -1);
  EXPECT_NE(Serial.output().find("Not a timestamp list"), std::string::npos);
}

TEST_F(TimestampListTest, RangeErrors) {
  seedSeries();
  JsonDocument result;
  EXPECT_EQ(db.getRecords("ghost", "{}", 0, 10, true, &result), -1);
  EXPECT_EQ(db.getRecords("bad name", "{}", 0, 10, true, &result), -1);
  EXPECT_EQ(db.getRecords("series", "{bad", 0, 10, true, &result), -1);
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecords("series", "{}", 0, 10, true, &result), -1);
}

TEST_F(TimestampListTest, LargeDescendingRangeOver255Records) {
  ASSERT_TRUE(db.createTimedList("big"));
  for (int i = 299; i >= 0; i--) ASSERT_TRUE(addTs("big", at(i), "x", i));  // newest first: worst case
  EXPECT_EQ(db.getRecordCount("big"), 300);
  JsonDocument result;
  EXPECT_EQ(db.getRecords("big", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &result, 300), 300);
  ASSERT_EQ(result.size(), 300u);
  Stamps s = stamps(result);
  for (int i = 0; i < 300; i++) EXPECT_EQ(s[i], at(299 - i));
  EXPECT_EQ(db.getRecords("big", "{}", at(100), at(200), true, &result), 99);
  EXPECT_EQ(result[0]["v"], 101);
  EXPECT_EQ(result[98]["v"], 199);
}

// ---------------------------------------------------------- update --------

TEST_F(TimestampListTest, UpdateWithoutTimestampKeepsEachRecordsTimestamp) {
  seedSeries();
  // all other fields are replaced, "_ts" is kept, position unchanged
  EXPECT_EQ(update("series", R"({"id":"r2"})", R"({"id":"r2-upd","note":"fixed"})"), 1);
  JsonDocument result;
  ASSERT_EQ(db.getRecords("series", "{}", &result), 5);
  EXPECT_EQ(ids(result), (Ids{"r0", "r1", "r2-upd", "r3", "r4"}));
  EXPECT_EQ(stamps(result), (Stamps{at(0), at(1), at(2), at(3), at(4)}));
  EXPECT_EQ(result[2]["note"], "fixed");
  EXPECT_TRUE(result[2]["v"].isNull());  // not merged: replaced like on a plain list
  EXPECT_EQ(lines("series")[2], "{\"_ts\":" + std::to_string(at(2)) + ",\"id\":\"r2-upd\",\"note\":\"fixed\"}");
}

TEST_F(TimestampListTest, UpdateWithoutTimestampUpdatesEveryMatch) {
  seedSeries();
  EXPECT_EQ(update("series", R"({"v":{"$gte":20}})", R"({"id":"hot","v":1})"), 3);
  JsonDocument result;
  ASSERT_EQ(db.getRecords("series", "{}", &result), 5);
  EXPECT_EQ(ids(result), (Ids{"r0", "r1", "hot", "hot", "hot"}));
  EXPECT_EQ(stamps(result), (Stamps{at(0), at(1), at(2), at(3), at(4)}));  // no duplicates, no moves
  EXPECT_EQ(db.getRecordCount("series"), 5);
  EXPECT_EQ(update("series", "{}", R"({"id":"all"})"), 5);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"all", "all", "all", "all", "all"}));
  EXPECT_EQ(rangeIds("series", at(0), at(2), true), (Ids{"all"}));
}

TEST_F(TimestampListTest, UpdateWithNullTimestampKeepsTimestamp) {
  seedSeries();
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"_ts":null,"id":"r1-upd"})"), 1);
  JsonDocument result;
  ASSERT_EQ(db.getRecords("series", R"({"id":"r1-upd"})", &result), 1);
  EXPECT_EQ(result[0]["_ts"], at(1));
  EXPECT_EQ(lines("series")[1], "{\"_ts\":" + std::to_string(at(1)) + ",\"id\":\"r1-upd\"}");
}

TEST_F(TimestampListTest, UpdateWithoutTimestampNoMatchChangesNothing) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  EXPECT_EQ(update("series", R"({"id":"nobody"})", R"({"id":"x"})"), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
}

TEST_F(TimestampListTest, UpdateRejectsInvalidTimestamp) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"_ts":"x","id":"r1"})"), -1);
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"_ts":-5,"id":"r1"})"), -1);
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"_ts":1.5,"id":"r1"})"), -1);
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"_ts":true,"id":"r1"})"), -1);
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"_ts":9007199254740992,"id":"r1"})"), -1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
  EXPECT_NE(Serial.output().find("needs a valid \"_ts\""), std::string::npos) << Serial.output();
}

TEST_F(TimestampListTest, UpdateRejectsEmptyRecordInBothModes) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  // without "_ts": {} would strip every field and leave only the stored "_ts"
  EXPECT_EQ(update("series", R"({"id":"r1"})", "{}"), -1);
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"_ts":null})"), -1);
  EXPECT_NE(Serial.output().find("Update needs at least one field besides \"_ts\""), std::string::npos) << Serial.output();
  // with "_ts": a record holding nothing but its "_ts"
  EXPECT_EQ(update("series", R"({"id":"r1"})", ("{\"_ts\":" + String(at(1)) + "}").c_str()), -1);
  EXPECT_EQ(update("series", R"({"id":"r1"})", ("{\"_ts\":" + String(at(9)) + "}").c_str()), -1);
  EXPECT_NE(Serial.output().find("Timestamp list needs at least one field besides \"_ts\""), std::string::npos) << Serial.output();
  // refused even when nothing matches
  EXPECT_EQ(update("series", R"({"id":"nobody"})", "{}"), -1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
  // the smallest valid updates
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"v":null})"), 1);
  EXPECT_EQ(update("series", ("{\"_ts\":" + String(at(1)) + "}").c_str(), ("{\"_ts\":" + String(at(1)) + ",\"id\":\"r1\"}").c_str()), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4"}));
  EXPECT_EQ(update("plainless", "{}", "{}"), -1);  // missing list
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(add("plain", R"({"id":"a"})"));
  EXPECT_EQ(update("plain", "{}", "{}"), 1);  // plain lists keep accepting any object
}

TEST_F(TimestampListTest, UpdateWithTimestampInPlaceKeepsPosition) {
  seedSeries();
  EXPECT_EQ(update("series", R"({"id":"r2"})", ("{\"_ts\":" + String(at(2)) + ",\"id\":\"r2-upd\",\"v\":7}").c_str()), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2-upd", "r3", "r4"}));
  EXPECT_EQ(db.getRecordCount("series"), 5);
  EXPECT_EQ(lines("series")[2], "{\"_ts\":" + std::to_string(at(2)) + ",\"id\":\"r2-upd\",\"v\":7}");
}

TEST_F(TimestampListTest, UpdateMovingTimestampReorders) {
  seedSeries();
  // r1 moves after r4
  EXPECT_EQ(update("series", R"({"id":"r1"})", ("{\"_ts\":" + String(at(9)) + ",\"id\":\"r1\"}").c_str()), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r2", "r3", "r4", "r1"}));
  // r4 moves before r0
  EXPECT_EQ(update("series", R"({"id":"r4"})", ("{\"_ts\":" + String(at(-1)) + ",\"id\":\"r4\"}").c_str()), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r4", "r0", "r2", "r3", "r1"}));
  JsonDocument result;
  db.getRecords("series", "{}", &result);
  EXPECT_TRUE(sortedAscending(stamps(result)));
}

TEST_F(TimestampListTest, UpdateOntoExistingTimestampReplacesThatRecord) {
  seedSeries();
  // r1 takes r3's timestamp: r3 goes away, no duplicate "_ts"
  EXPECT_EQ(update("series", R"({"id":"r1"})", ("{\"_ts\":" + String(at(3)) + ",\"id\":\"r1\"}").c_str()), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r2", "r1", "r4"}));
  EXPECT_EQ(db.getRecordCount("series"), 4);
}

TEST_F(TimestampListTest, UpdateWithTimestampMatchingSeveralRecordsIsRefused) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  EXPECT_EQ(update("series", R"({"v":{"$gte":20}})", ("{\"_ts\":" + String(at(7)) + ",\"id\":\"merged\"}").c_str()), -1);
  EXPECT_EQ(update("series", "{}", ("{\"_ts\":" + String(at(2)) + ",\"id\":\"all\"}").c_str()), -1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);  // nothing written, not even a temp file
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("series").c_str()));
  EXPECT_NE(Serial.output().find("Selector matches 3 records"), std::string::npos) << Serial.output();
  // the same selector works without "_ts"
  EXPECT_EQ(update("series", R"({"v":{"$gte":20}})", R"({"id":"hot"})"), 3);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "hot", "hot", "hot"}));
}

TEST_F(TimestampListTest, UpdateWithTimestampMatchingOneOfDuplicateValuesWorks) {
  seedSeries();
  // two records share v=0? no: make two share a value, then select one by id
  EXPECT_EQ(update("series", R"({"id":"r3"})", R"({"id":"r3","v":10})"), 1);  // r1 and r3 now have v=10
  EXPECT_EQ(update("series", R"({"v":10})", ("{\"_ts\":" + String(at(9)) + ",\"id\":\"x\"}").c_str()), -1);
  EXPECT_EQ(update("series", R"({"v":10,"id":"r3"})", ("{\"_ts\":" + String(at(9)) + ",\"id\":\"r3-moved\"}").c_str()), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r4", "r3-moved"}));
}

TEST_F(TimestampListTest, UpdateWithNoMatchChangesNothingEvenIfTimestampExists) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  EXPECT_EQ(update("series", R"({"id":"nobody"})", ("{\"_ts\":" + String(at(2)) + ",\"id\":\"ghost\"}").c_str()), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
}

TEST_F(TimestampListTest, UpdateStoresTimestampFirst) {
  seedSeries();
  EXPECT_EQ(update("series", R"({"id":"r0"})", ("{\"id\":\"r0\",\"_ts\":" + String(at(0)) + "}").c_str()), 1);
  EXPECT_EQ(lines("series")[0], "{\"_ts\":" + std::to_string(at(0)) + ",\"id\":\"r0\"}");
  EXPECT_EQ(update("series", R"({"id":"r0"})", R"({"id":"r0b","k":1})"), 1);
  EXPECT_EQ(lines("series")[0], "{\"_ts\":" + std::to_string(at(0)) + ",\"id\":\"r0b\",\"k\":1}");
}

TEST_F(TimestampListTest, UpdateErrorsOnMissingListAndBadSelector) {
  JsonDocument result;
  EXPECT_EQ(update("ghost", "{}", R"({"id":"x"})"), -1);
  ASSERT_TRUE(db.createTimedList("series"));
  EXPECT_EQ(update("series", "{bad", R"({"id":"x"})"), -1);
  EXPECT_EQ(update("series", "{}", R"({"id":"x"})"), 0);  // empty list
  EXPECT_EQ(update("series", "{}", R"({"_ts":5,"id":"x"})"), 0);
  EXPECT_EQ(db.getRecordCount("series"), 0);
  SPIFFS.failOpen("r");
  EXPECT_EQ(update("series", "{}", R"({"_ts":5,"id":"x"})"), -1);
}

TEST_F(TimestampListTest, UpdateWithTimestampFailsWhenRewriteOpenFails) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  SPIFFS.failOpen("w");
  EXPECT_EQ(update("series", R"({"id":"r1"})", ("{\"_ts\":" + String(at(9)) + ",\"id\":\"r1\"}").c_str()), -1);
  EXPECT_EQ(update("series", R"({"id":"r1"})", R"({"id":"r1"})"), -1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
}

// ------------------------------------------------------ max records -------

TEST_F(TimestampListTest, PlainListRefusesRecordsBeyondMaxRecords) {
  db.setMaxRecords(3);
  ASSERT_TRUE(db.createList("plain"));
  EXPECT_TRUE(add("plain", R"({"id":"a"})"));
  EXPECT_TRUE(add("plain", R"({"id":"b"})"));
  EXPECT_TRUE(add("plain", R"({"id":"c"})"));
  EXPECT_FALSE(add("plain", R"({"id":"d"})"));
  EXPECT_NE(Serial.output().find("List full, max records 3"), std::string::npos) << Serial.output();
  EXPECT_EQ(db.getRecordCount("plain"), 3);
  EXPECT_EQ(findIds("plain", "{}"), (Ids{"a", "b", "c"}));
  // room again after a delete
  EXPECT_EQ(db.deleteRecords("plain", R"({"id":"b"})"), 1);
  EXPECT_TRUE(add("plain", R"({"id":"d"})"));
  EXPECT_EQ(findIds("plain", "{}"), (Ids{"a", "c", "d"}));
  // update never needs room
  EXPECT_EQ(update("plain", "{}", R"({"id":"u"})"), 3);
}

TEST_F(TimestampListTest, PlainListBatchStoresOnlyWhatFits) {
  db.setMaxRecords(4);
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(add("plain", R"({"id":"a"})"));
  JsonDocument batch;
  deserializeJson(batch, R"([{"id":"b"},{"id":"c"},7,{"id":"d"},{"id":"e"}])");
  EXPECT_EQ(db.addRecords("plain", batch.as<JsonArray>()), 3);  // b, c, d: the first ones that fit
  EXPECT_EQ(findIds("plain", "{}"), (Ids{"a", "b", "c", "d"}));
  EXPECT_EQ(db.addRecords("plain", batch.as<JsonArray>()), 0);
  EXPECT_EQ(db.getRecordCount("plain"), 4);
}

TEST_F(TimestampListTest, TimestampListRefusesNewRecordsWhenFullButTakesReplacements) {
  db.setMaxRecords(5);
  seedSeries();
  EXPECT_FALSE(addTs("series", at(5), "newer"));       // append path
  EXPECT_FALSE(addTs("series", at(-1), "older"));      // rewrite path
  EXPECT_FALSE(addTs("series", at(2) + 1, "between"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4"}));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
  EXPECT_TRUE(addTs("series", at(2), "r2-new"));        // replacement needs no room
  EXPECT_TRUE(addTs("series", at(4), "r4-new"));
  EXPECT_TRUE(addTs("series", at(0), "r0-new"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0-new", "r1", "r2-new", "r3", "r4-new"}));
  EXPECT_EQ(db.getRecordCount("series"), 5);
  // a gap makes room for exactly one
  EXPECT_EQ(db.deleteRecords("series", R"({"id":"r3"})"), 1);
  EXPECT_TRUE(addTs("series", at(7), "r7"));
  EXPECT_FALSE(addTs("series", at(8), "r8"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0-new", "r1", "r2-new", "r4-new", "r7"}));
}

TEST_F(TimestampListTest, TimestampBatchIsSortedBeforeCapacityApplies) {
  db.setMaxRecords(6);
  seedSeries();  // 5 stored, room for one
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(9)) + ",\"id\":\"r9\"},"
                         "{\"_ts\":" + String(at(7)) + ",\"id\":\"r7\"},"
                         "{\"_ts\":" + String(at(8)) + ",\"id\":\"r8\"}]");
  // all newer (append path): sorted first, so the oldest of them, r7, is the one that fits
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4", "r7"}));
  EXPECT_EQ(db.getRecordCount("series"), 6);
}

TEST_F(TimestampListTest, TimestampBatchMergeAdmitsOldestNewRecordsAndAllReplacements) {
  db.setMaxRecords(7);
  seedSeries();  // 5 stored, room for two
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(9)) + ",\"id\":\"r9\"},"     // new, 3rd oldest new: no room
                         "{\"_ts\":" + String(at(3)) + ",\"id\":\"r3-new\"},"  // replacement: always stored
                         "{\"_ts\":" + String(at(-1)) + ",\"id\":\"r-1\"},"    // new, oldest: fits
                         "{\"_ts\":" + String(at(6)) + ",\"id\":\"r6\"},"      // new, 2nd oldest: fits
                         "{\"_ts\":" + String(at(0)) + ",\"id\":\"r0-new\"},"  // replacement
                         "{\"_ts\":" + String(at(6)) + ",\"id\":\"r6-last\"}]"); // same "_ts" in batch: last wins
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 4);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r-1", "r0-new", "r1", "r2", "r3-new", "r4", "r6-last"}));
  EXPECT_EQ(db.getRecordCount("series"), 7);
  EXPECT_NE(Serial.output().find("List full, max records 7"), std::string::npos) << Serial.output();
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
}

TEST_F(TimestampListTest, FullListBatchOfOnlyNewRecordsWritesNothing) {
  db.setMaxRecords(5);
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(-1)) + ",\"id\":\"a\"},{\"_ts\":" + String(at(9)) + ",\"id\":\"b\"}]");
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
}

TEST_F(TimestampListTest, LoweringMaxRecordsBelowCountOnlyAllowsReplacements) {
  seedSeries();
  db.setMaxRecords(2);
  EXPECT_FALSE(addTs("series", at(9), "new"));
  EXPECT_TRUE(addTs("series", at(1), "r1-new"));
  JsonDocument result;
  EXPECT_EQ(db.getRecords("series", "{}", &result, 100), 5);  // maxRecords also caps reads, so ask for more
  EXPECT_EQ(ids(result), (Ids{"r0", "r1-new", "r2", "r3", "r4"}));
  EXPECT_EQ(db.getRecordCount("series"), 5);
  EXPECT_EQ(update("series", R"({"id":"r2"})", R"({"id":"r2-upd"})"), 1);  // updates never need room
  db.setMaxRecords(0);
  ASSERT_TRUE(db.createList("plain"));
  EXPECT_FALSE(add("plain", R"({"id":"a"})"));
  EXPECT_EQ(db.getRecordCount("plain"), 0);
}

TEST_F(TimestampListTest, MaxRecordsCountsOnlyValidRecords) {
  db.setMaxRecords(3);
  ASSERT_TRUE(db.createTimedList("series"));
  SPIFFS.writeRaw(listPath("series"),
                  "{\"id\":\"no-ts\"}\r\n"
                  "{\"_ts\":1793640967000,\"id\":\"ok1\"}\r\n"
                  "{broken\r\n"
                  "{\"_ts\":1793640968000,\"id\":\"ok2\"}\r\n");
  EXPECT_EQ(db.getRecordCount("series"), 2);
  EXPECT_TRUE(addTs("series", 1793640969000LL, "ok3"));  // 2 valid + 1 = 3
  EXPECT_FALSE(addTs("series", 1793640970000LL, "ok4"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"ok1", "ok2", "ok3"}));
}

// ---------------------------------------------------------- delete --------

TEST_F(TimestampListTest, DeleteLeavesGapsAndOrder) {
  seedSeries();
  EXPECT_EQ(db.deleteRecords("series", R"({"id":"r2"})"), 1);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r3", "r4"}));
  EXPECT_EQ(rangeIds("series", at(1), at(4), true), (Ids{"r3"}));
  ASSERT_TRUE(addTs("series", at(2), "r2-again"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2-again", "r3", "r4"}));
}

TEST_F(TimestampListTest, DeleteOlderThanIsTheRetentionIdiom) {
  seedSeries();
  EXPECT_EQ(db.deleteRecords("series", "{\"_ts\":{\"$lt\":" + String(at(3)) + "}}"), 3);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r3", "r4"}));
}

TEST_F(TimestampListTest, DeleteAllThenAddStartsFresh) {
  seedSeries();
  EXPECT_EQ(db.deleteRecords("series", "{}"), 5);
  EXPECT_EQ(db.getRecordCount("series"), 0);
  EXPECT_TRUE(db.isTimestampList("series"));
  EXPECT_TRUE(addTs("series", at(0), "x"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"x"}));
}

// ----------------------------------------------------------- batch --------

TEST_F(TimestampListTest, AddRecordsStoresValidOnesBestEffort) {
  ASSERT_TRUE(db.createTimedList("series"));
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(3)) + ",\"id\":\"r3\"},"
                         "{\"id\":\"no-ts\"},"
                         "{\"_ts\":" + String(at(1)) + ",\"id\":\"r1\"},"
                         "{\"_ts\":\"bad\",\"id\":\"bad-ts\"},"
                         "{\"_ts\":" + String(at(2)) + ",\"id\":\"r2\"},"
                         "42,"
                         "{\"_ts\":" + String(at(0)) + ",\"id\":\"r0\"}]");
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 4);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3"}));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
}

TEST_F(TimestampListTest, AddRecordsMergesIntoExistingDataWithOneRewrite) {
  seedSeries();
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(6)) + ",\"id\":\"r6\"},"
                         "{\"_ts\":" + String(at(2)) + ",\"id\":\"r2-new\"},"
                         "{\"_ts\":" + String(at(-1)) + ",\"id\":\"r-1\"},"
                         "{\"_ts\":" + String(at(2)) + ",\"id\":\"r2-last\"}]");  // same "_ts" twice: last wins
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 3);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r-1", "r0", "r1", "r2-last", "r3", "r4", "r6"}));
  EXPECT_EQ(db.getRecordCount("series"), 7);
}

TEST_F(TimestampListTest, AddRecordsAppendsWhenAllAreNewer) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(7)) + ",\"id\":\"r7\"},{\"_ts\":" + String(at(5)) + ",\"id\":\"r5\"}]");
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 2);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")).rfind(before, 0), 0u);  // old content untouched
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4", "r5", "r7"}));
}

TEST_F(TimestampListTest, AddRecordsEdgeCases) {
  ASSERT_TRUE(db.createTimedList("series"));
  JsonDocument empty;
  deserializeJson(empty, "[]");
  EXPECT_EQ(db.addRecords("series", empty.as<JsonArray>()), 0);
  JsonDocument invalid;
  deserializeJson(invalid, R"([{"id":"a"},{"_ts":-1}])");
  EXPECT_EQ(db.addRecords("series", invalid.as<JsonArray>()), 0);
  EXPECT_EQ(db.getRecordCount("series"), 0);
  JsonDocument one;
  deserializeJson(one, R"([{"_ts":1,"id":"a"}])");
  EXPECT_EQ(db.addRecords("ghost", one.as<JsonArray>()), -1);
  EXPECT_EQ(db.addRecords("bad name", one.as<JsonArray>()), -1);
}

TEST_F(TimestampListTest, AddRecordsOnPlainListAppendsObjects) {
  ASSERT_TRUE(db.createList("plain"));
  JsonDocument batch;
  deserializeJson(batch, R"([{"id":"a"},7,{"id":"b"}])");
  EXPECT_EQ(db.addRecords("plain", batch.as<JsonArray>()), 2);
  EXPECT_EQ(findIds("plain", "{}"), (Ids{"a", "b"}));
}

TEST_F(TimestampListTest, AddRecordsFailedRewriteStoresNothing) {
  seedSeries();
  std::string before = SPIFFS.readRaw(listPath("series"));
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(-1)) + ",\"id\":\"old\"},{\"_ts\":" + String(at(9)) + ",\"id\":\"new\"}]");
  SPIFFS.failOpen("w");
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("series")), before);
}

// ------------------------------------------------------ cached state ------

TEST_F(TimestampListTest, MarkerHoldsListState) {
  ASSERT_TRUE(db.createTimedList("series"));
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(0, -1, 0));
  ASSERT_TRUE(addTs("series", at(0), "r0"));
  ASSERT_TRUE(addTs("series", at(1), "r1"));
  size_t size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(2, at(1), size));
  ASSERT_TRUE(addTs("series", at(0) - STEP, "older"));  // rewrite
  size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(3, at(1), size));
  ASSERT_EQ(db.deleteRecords("series", R"({"id":"r1"})"), 1);  // newest gone: last moves back
  size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(2, at(0), size));
  ASSERT_EQ(db.deleteRecords("series", "{}"), 2);
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(0, -1, 0));
  // a replacement keeps the count, a keep-"_ts" update keeps everything but the size
  ASSERT_TRUE(addTs("series", at(5), "r5"));
  ASSERT_TRUE(addTs("series", at(5), "r5-new"));
  size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(1, at(5), size));
  ASSERT_EQ(update("series", "{}", R"({"id":"r5-updated"})"), 1);
  size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(1, at(5), size));
  // a move-"_ts" update can change the newest "_ts"
  ASSERT_EQ(update("series", "{}", ("{\"_ts\":" + String(at(9)) + ",\"id\":\"moved\"}").c_str()), 1);
  size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(1, at(9), size));
}

TEST_F(TimestampListTest, AppendingNewerRecordDoesNotReadTheListFile) {
  ASSERT_TRUE(db.createTimedList("series"));
  for (int i = 0; i < 50; i++) ASSERT_TRUE(addTs("series", at(i), "x", i));
  SPIFFS.resetStats();
  ASSERT_TRUE(addTs("series", at(50), "newest"));
  // only the last byte is looked at, to terminate a torn line if any
  EXPECT_LE(SPIFFS.bytesRead(listPath("series")), 1u);
  SPIFFS.resetStats();
  JsonDocument batch;
  deserializeJson(batch, "[{\"_ts\":" + String(at(52)) + ",\"id\":\"b\"},{\"_ts\":" + String(at(51)) + ",\"id\":\"a\"}]");
  EXPECT_EQ(db.addRecords("series", batch.as<JsonArray>()), 2);
  EXPECT_LE(SPIFFS.bytesRead(listPath("series")), 1u);
  // a full list is turned away without reading it either
  db.setMaxRecords(53);
  SPIFFS.resetStats();
  EXPECT_FALSE(addTs("series", at(60), "none"));
  EXPECT_LE(SPIFFS.bytesRead(listPath("series")), 1u);
  // and the count comes from the state as long as it matches the file
  SPIFFS.resetStats();
  EXPECT_EQ(db.getRecordCount("series"), 53);
  EXPECT_EQ(SPIFFS.bytesRead(listPath("series")), 0u);
  SPIFFS.writeRaw(listPath("series"), SPIFFS.readRaw(listPath("series")) + "{\"_ts\":1");  // torn line: sizes differ
  EXPECT_EQ(db.getRecordCount("series"), 53);
  EXPECT_GT(SPIFFS.bytesRead(listPath("series")), 1000u);  // scanned
  JsonDocument result;
  EXPECT_EQ(db.getRecords("series", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &result, 3), 53);
  EXPECT_EQ(ids(result), (Ids{"b", "a", "newest"}));
}

TEST_F(TimestampListTest, OutOfOrderAddReadsAndRewritesOnce) {
  seedSeries();
  size_t size = SPIFFS.readRaw(listPath("series")).size();
  SPIFFS.resetStats();
  ASSERT_TRUE(addTs("series", at(2) + 1, "mid"));
  EXPECT_GE(SPIFFS.bytesRead(listPath("series")), size);      // the merge reads it
  EXPECT_LT(SPIFFS.bytesRead(listPath("series")), 2 * size);  // but only once
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "mid", "r3", "r4"}));
}

TEST_F(TimestampListTest, EmptyOrCorruptMarkerStateIsRebuilt) {
  seedSeries();
  const char* broken[] = {"", "garbage", "{\"count\":\"5\"}", "{\"count\":-1,\"last\":1,\"size\":1}",
                          "{\"count\":5,\"last\":9007199254740992,\"size\":1}", "{\"count\":5,\"last\":1.5,\"size\":1}"};
  int n = 5;
  for (const char* content : broken) {
    SPIFFS.writeRaw(tsMarkerPath("series"), content);
    EXPECT_TRUE(db.isTimestampList("series")) << content;
    ASSERT_TRUE(addTs("series", at(n), "x", n)) << content;
    n++;
    size_t size = SPIFFS.readRaw(listPath("series")).size();
    EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(n, at(n - 1), size)) << content;
  }
  JsonDocument result;
  ASSERT_EQ(db.getRecords("series", "{}", &result), n);
  EXPECT_TRUE(sortedAscending(stamps(result)));
}

TEST_F(TimestampListTest, StateUnderstatingTheFileIsNotTrusted) {
  // The list file was replaced behind the DB's back (hand edit, uploaded
  // image): the cached state does not match the file size any more
  ASSERT_TRUE(db.createTimedList("series"));
  SPIFFS.writeRaw(listPath("series"),
                  "{\"_ts\":1793640967000,\"id\":\"a\"}\n"
                  "{\"_ts\":1793640969000,\"id\":\"c\"}\n");
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(0, -1, 0));  // says empty
  ASSERT_TRUE(addTs("series", 1793640968000LL, "b"));  // would be appended out of order if trusted
  EXPECT_EQ(findIds("series", "{}"), (Ids{"a", "b", "c"}));
  size_t size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(3, 1793640969000LL, size));
  // likewise a state overstating a shrunken file
  SPIFFS.writeRaw(listPath("series"), "{\"_ts\":1793640967000,\"id\":\"a\"}\n");
  db.setMaxRecords(2);
  ASSERT_TRUE(addTs("series", 1793640970000LL, "d"));  // the stale count of 3 would refuse this
  EXPECT_EQ(findIds("series", "{}"), (Ids{"a", "d"}));
}

TEST_F(TimestampListTest, TornAppendInvalidatesTheState) {
  seedSeries();
  // what flash holds when power was lost halfway through an append: the
  // state already describes the finished append, the file does not
  SPIFFS.writeRaw(listPath("series"), SPIFFS.readRaw(listPath("series")) + "{\"_ts\":1793640999");
  ASSERT_TRUE(addTs("series", at(5), "r5"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4", "r5"}));
  EXPECT_EQ(db.getRecordCount("series"), 6);
  size_t size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(6, at(5), size));
  // the torn line was counted by nobody: capacity is exact
  db.setMaxRecords(7);
  EXPECT_TRUE(addTs("series", at(6), "r6"));
  EXPECT_FALSE(addTs("series", at(7), "r7"));
}

TEST_F(TimestampListTest, OlderVersionMarkerWithoutStateKeepsWorking) {
  seedSeries();
  SPIFFS.writeRaw(tsMarkerPath("series"), "");  // marker as written by the previous version
  EXPECT_TRUE(db.isTimestampList("series"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4"}));
  EXPECT_EQ(db.getRecordCount("series"), 5);
  ASSERT_TRUE(addTs("series", at(5), "r5"));
  ASSERT_TRUE(addTs("series", at(2) + 1, "mid"));
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "mid", "r3", "r4", "r5"}));
  size_t size = SPIFFS.readRaw(listPath("series")).size();
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), tsState(7, at(5), size));
}

TEST_F(TimestampListTest, ReadsNeverTouchTheMarkerState) {
  seedSeries();
  SPIFFS.writeRaw(tsMarkerPath("series"), "garbage");
  EXPECT_EQ(db.getRecordCount("series"), 5);
  EXPECT_EQ(findIds("series", "{}"), (Ids{"r0", "r1", "r2", "r3", "r4"}));
  EXPECT_EQ(rangeIds("series", at(0), at(4), false), (Ids{"r3", "r2", "r1"}));
  EXPECT_EQ(SPIFFS.readRaw(tsMarkerPath("series")), "garbage");
}

// ------------------------------------------------------- invariants -------

// Random adds, batch adds, updates and deletes checked against an in-memory
// model: the file always holds exactly the model's records, sorted by "_ts"
// with no duplicates, and every read/range/count agrees with the model.
TEST_F(TimestampListTest, RandomOperationsKeepSortedUniqueStorage) {
  const int MAX = 12;
  db.setMaxRecords(MAX);
  ASSERT_TRUE(db.createTimedList("series"));
  std::map<long long, int> model;  // "_ts" -> v
  unsigned long long seed = 12345;
  auto rnd = [&](int n) {
    seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<int>((seed >> 33) % n);
  };
  auto check = [&](int step) {
    std::vector<std::string> stored = lines("series");
    ASSERT_EQ(stored.size(), model.size()) << "step " << step;
    JsonDocument result;
    ASSERT_EQ(db.getRecords("series", "{}", &result, 1000), (int)model.size()) << "step " << step;
    size_t i = 0;
    for (auto& kv : model) {
      EXPECT_EQ(stored[i].rfind("{\"_ts\":" + std::to_string(kv.first) + ",", 0), 0u) << "step " << step;
      EXPECT_EQ(result[i]["_ts"].as<long long>(), kv.first) << "step " << step;
      EXPECT_EQ(result[i]["v"].as<int>(), kv.second) << "step " << step;
      i++;
    }
    EXPECT_EQ(db.getRecordCount("series"), (int)model.size()) << "step " << step;
  };
  for (int step = 0; step < 200; step++) {
    int op = rnd(10);
    if (op < 4) {  // single add, timestamps from a small range so clashes are common
      long long ts = at(rnd(30));
      int v = rnd(6);  // few distinct values so selectors often match several records
      bool fits = model.count(ts) > 0 || (int)model.size() < MAX;
      EXPECT_EQ(addTs("series", ts, "x", v), fits) << "step " << step;
      if (fits) model[ts] = v;
    } else if (op < 6) {  // batch add: sorted and de-duplicated, then the oldest new ones fill the room
      JsonDocument batch;
      JsonArray arr = batch.to<JsonArray>();
      std::map<long long, int> sortedBatch;
      int n = 1 + rnd(5);
      for (int k = 0; k < n; k++) {
        long long ts = at(rnd(30));
        int v = rnd(6);
        JsonObject o = arr.add<JsonObject>();
        o["_ts"] = ts;
        o["v"] = v;
        sortedBatch[ts] = v;  // last one given wins
      }
      int expectedStored = 0;
      for (auto& kv : sortedBatch) {
        if (model.count(kv.first) > 0 || (int)model.size() < MAX) {
          model[kv.first] = kv.second;
          expectedStored++;
        }
      }
      EXPECT_EQ(db.addRecords("series", arr), expectedStored) << "step " << step;
    } else if (op < 7 && !model.empty()) {  // update with "_ts": only when the selector matches one record
      auto it = model.begin();
      std::advance(it, rnd((int)model.size()));
      int oldV = it->second;
      long long newTs = at(rnd(30));
      int matches = 0;
      for (auto& m : model) if (m.second == oldV) matches++;
      int newV = rnd(6);
      JsonDocument upd;
      upd["_ts"] = newTs;
      upd["v"] = newV;
      int rc = db.updateRecords("series", "{\"v\":" + String(oldV) + "}", upd.as<JsonObject>());
      if (matches == 1) {
        EXPECT_EQ(rc, 1) << "step " << step;
        model.erase(it);
        model[newTs] = newV;  // replaces whatever held newTs
      } else {
        EXPECT_EQ(rc, -1) << "step " << step;
      }
    } else if (op < 8 && !model.empty()) {  // update without "_ts": every match keeps its "_ts"
      auto it = model.begin();
      std::advance(it, rnd((int)model.size()));
      int oldV = it->second;
      int newV = rnd(6);
      int matches = 0;
      for (auto& m : model) if (m.second == oldV) { m.second = newV; matches++; }
      JsonDocument upd;
      upd["v"] = newV;
      EXPECT_EQ(db.updateRecords("series", "{\"v\":" + String(oldV) + "}", upd.as<JsonObject>()), matches) << "step " << step;
    } else if (!model.empty()) {  // delete a time window
      long long from = at(rnd(30)), to = from + rnd(5) * STEP;
      int expected = 0;
      for (auto m = model.begin(); m != model.end();) {
        if (m->first >= from && m->first <= to) { m = model.erase(m); expected++; } else ++m;
      }
      EXPECT_EQ(db.deleteRecords("series", "{\"_ts\":{\"$gte\":" + String(from) + ",\"$lte\":" + String(to) + "}}"), expected) << "step " << step;
    }
    check(step);
    // a random exclusive range, both directions
    long long a = at(rnd(30)) - 1, b = at(rnd(30)) + 1;
    std::vector<long long> expected;
    for (auto& kv : model) if (kv.first > a && kv.first < b) expected.push_back(kv.first);
    JsonDocument asc, desc;
    EXPECT_EQ(db.getRecords("series", "{}", a, b, true, &asc, 1000), (int)expected.size()) << "step " << step;
    EXPECT_EQ(stamps(asc), expected) << "step " << step;
    EXPECT_EQ(db.getRecords("series", "{}", a, b, false, &desc, 1000), (int)expected.size()) << "step " << step;
    std::reverse(expected.begin(), expected.end());
    EXPECT_EQ(stamps(desc), expected) << "step " << step;
  }
  EXPECT_FALSE(SPIFFS.exists(tmpPath("series").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("series").c_str()));
}

// ------------------------------------------------------- end to end -------

TEST_F(TimestampListTest, SensorLoggingScenario) {
  ASSERT_TRUE(db.createTimedList("temps"));
  // Readings arrive mostly in order, one late, one corrected
  long long base = 1793640960000LL;
  for (int i = 0; i < 10; i++) {
    if (i == 5) continue;  // missed reading
    JsonDocument doc;
    doc["_ts"] = base + i * 60000;
    doc["temp"] = 20.0 + i;
    doc["sensor"] = "s1";
    ASSERT_TRUE(db.addRecord("temps", doc.as<JsonObject>()));
  }
  JsonDocument late;
  late["_ts"] = base + 5 * 60000;
  late["temp"] = 25.0;
  late["sensor"] = "s1";
  ASSERT_TRUE(db.addRecord("temps", late.as<JsonObject>()));  // fills the gap
  JsonDocument fix;
  fix["_ts"] = base + 9 * 60000;
  fix["temp"] = 29.5;
  fix["sensor"] = "s1";
  ASSERT_TRUE(db.addRecord("temps", fix.as<JsonObject>()));  // corrects the last reading
  EXPECT_EQ(db.getRecordCount("temps"), 10);

  // last three readings, newest first
  JsonDocument result;
  ASSERT_EQ(db.getRecords("temps", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &result, 3), 10);
  ASSERT_EQ(result.size(), 3u);
  EXPECT_EQ(result[0]["_ts"], base + 9 * 60000);
  EXPECT_DOUBLE_EQ(result[0]["temp"].as<double>(), 29.5);
  EXPECT_EQ(result[2]["_ts"], base + 7 * 60000);

  // readings between minute 2 and minute 6, exclusive, hot ones only
  ASSERT_EQ(db.getRecords("temps", R"({"temp":{"$gte":24}})", base + 2 * 60000, base + 6 * 60000, true, &result), 2);
  EXPECT_EQ(result[0]["_ts"], base + 4 * 60000);
  EXPECT_EQ(result[1]["_ts"], base + 5 * 60000);

  // retention: drop everything older than minute 8
  EXPECT_EQ(db.deleteRecords("temps", "{\"_ts\":{\"$lt\":" + String(base + 8 * 60000) + "}}"), 8);
  EXPECT_EQ(db.getRecordCount("temps"), 2);
  EXPECT_TRUE(db.deleteList("temps"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

// ------------------------------------------- cross-feature integration ----

TEST_F(TimestampListTest, CreateTimedListEnforcesMaxListCount) {
  db.setMaxListCount(2);
  EXPECT_TRUE(db.createList("plain"));
  EXPECT_TRUE(db.createTimedList("series"));
  EXPECT_FALSE(db.createTimedList("third"));
  EXPECT_FALSE(db.isTimestampList("third"));
  EXPECT_FALSE(SPIFFS.exists(tsMarkerPath("third").c_str()));
  EXPECT_TRUE(db.deleteList("plain"));
  EXPECT_TRUE(db.createTimedList("third"));
  EXPECT_TRUE(db.isTimestampList("third"));
}

TEST_F(TimestampListTest, RemoveAllListsDeletesTimestampListsAndMarkers) {
  seedSeries("s1");
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(db.createList("comp", true));
  EXPECT_TRUE(db.removeAllLists());
  EXPECT_FALSE(db.isTimestampList("s1"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(TimestampListTest, ExportAndImportAllPreservesTimestampListAndClearsReplacedMarkers) {
  seedSeries("temps");
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(db.createList("comp", true));
  ASSERT_TRUE(add("plain", R"({"k":"v"})"));
  ASSERT_TRUE(add("comp", R"({"k":1})"));

  ASSERT_TRUE(db.exportAll("/all.dm"));
  ASSERT_TRUE(db.removeAllLists());
  // Add a different timestamp list that is not in the archive and a plain list
  // sharing the name "temps" with a stale marker check
  seedSeries("extra");
  ASSERT_TRUE(db.createTimedList("plain2"));
  EXPECT_TRUE(db.importAll("/all.dm"));

  EXPECT_TRUE(db.isTimestampList("temps"));
  EXPECT_FALSE(db.isTimestampList("plain"));
  EXPECT_FALSE(db.isTimestampList("comp"));
  EXPECT_FALSE(db.isTimestampList("extra"));
  EXPECT_FALSE(SPIFFS.exists(tsMarkerPath("extra").c_str()));
  EXPECT_EQ(db.getRecordCount("temps"), 5);
  EXPECT_EQ(rangeIds("temps", at(0), at(4), false), (Ids{"r3", "r2", "r1"}));
}

TEST_F(TimestampListTest, ImportListRemovesTimestampMarkerWhenOverwriting) {
  seedSeries("temps");
  ASSERT_TRUE(db.createList("src"));
  ASSERT_TRUE(add("src", R"({"k":"plain"})"));
  ASSERT_TRUE(db.exportList("src", "/plain.jsonl", false));

  EXPECT_TRUE(db.importList("temps", "/plain.jsonl", false));
  EXPECT_FALSE(db.isTimestampList("temps"));
  EXPECT_FALSE(SPIFFS.exists(tsMarkerPath("temps").c_str()));
  EXPECT_EQ(db.getRecordCount("temps"), 1);
  EXPECT_TRUE(add("temps", R"({"k":"no-ts"})"));
}

TEST_F(TimestampListTest, AggregatesWorkOnTimestampLists) {
  seedSeries("temps");
  EXPECT_DOUBLE_EQ(db.getAggregate("temps", "{}", "v", SUM), 100.0);
  EXPECT_DOUBLE_EQ(db.getAggregate("temps", R"({"_ts":{"$gte":1793640969000}})", "v", AVG), 30.0);
}

class TimestampCloudSyncTest : public CloudSyncTest {};

TEST_F(TimestampCloudSyncTest, BatchAddLogsEachStoredRecordAndRestoreClearsMarkerCache) {
  ASSERT_TRUE(db.createTimedList("temps"));
  ASSERT_TRUE(db.enableListSync("temps"));
  JsonDocument batch;
  deserializeJson(batch, R"([{"_ts":1793640968000,"v":2},{"bad":1},{"_ts":1793640967000,"v":1}])");
  EXPECT_EQ(db.addRecords("temps", batch.as<JsonArray>()), 2);
  EXPECT_EQ(oplogLines("temps").size(), 2u);

  // Sync and restore from cloud; cached .ts state must stay valid after restore
  ASSERT_TRUE(enableSync());
  ASSERT_EQ(connectAndSync(), 1);
  cloudSends(statusJson("temps", inst("temps").c_str(), 2));
  EXPECT_EQ(db.restoreFromCloud("temps"), 1);
  cloudSends(snapshotJson("temps", inst("temps").c_str(), 5, 0, true, R"([{"_ts":1793640969000,"v":3}])"));
  EXPECT_TRUE(db.isTimestampList("temps"));
  EXPECT_EQ(db.getRecordCount("temps"), 1);
  JsonDocument res;
  EXPECT_EQ(db.getRecords("temps", "{}", 0, 1793640970000LL, true, &res), 1);
  EXPECT_EQ(res[0]["v"], 3);
}
