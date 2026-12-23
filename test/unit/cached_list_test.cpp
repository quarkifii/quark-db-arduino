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

// Cached lists: enable/disable, reads served from memory, writes kept in
// step with the file, filtering of the in-memory objects, and the memory limits that turn a
// list back into a file-only list without ever failing an operation.
#include "test_helpers.h"
#include "cloud_test_helpers.h"

class CachedListTest : public QuarkDBTest {
 protected:
  // Bytes the cache accounts for a list: the JSON text of its records.
  static size_t recordBytes(const std::string& list) {
    std::string raw = SPIFFS.readRaw(listPath(list));
    size_t bytes = 0, start = 0;
    while (start < raw.size()) {
      size_t end = raw.find('\n', start);
      if (end == std::string::npos) end = raw.size();
      String line(raw.substr(start, end - start));
      line.trim();
      bytes += line.length();
      start = end + 1;
    }
    return bytes;
  }
  static int lineCount(const std::string& list) {
    std::string raw = SPIFFS.readRaw(listPath(list));
    int n = 0;
    for (char c : raw) n += c == '\n';
    return n;
  }
  static bool has(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
  }
  const Names everyone{"alice", "bob", "carol", "dave", "erin"};
};

// ------------------------------------------------------ enable/disable ----

TEST_F(CachedListTest, DefaultsAndSystemLimits) {
  EXPECT_EQ(db.getMaxCachedList(), __QUARKDB_MAX_CACHED_LISTS__);
  EXPECT_EQ(db.getMaxCacheRecordsSize(), __QUARKDB_MAX_CACHE_RECORDS_SIZE__);
  EXPECT_LE(__QUARKDB_MAX_CACHED_LISTS__, __QUARKDB_SYSTEM_MAX_CACHED_LISTS__);
  EXPECT_LE(__QUARKDB_MAX_CACHE_RECORDS_SIZE__, __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__);
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
}

TEST_F(CachedListTest, EnableRequiresAnExistingList) {
  EXPECT_FALSE(db.enableCachedList("ghost"));
  EXPECT_FALSE(db.enableCachedList("bad name"));
  EXPECT_FALSE(db.enableCachedList(""));
  EXPECT_FALSE(db.isListCached("ghost"));
  EXPECT_EQ(db.getCachedListCount(), 0);
  ASSERT_TRUE(db.createList("people"));
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(db.getCachedListCount(), 1);
}

TEST_F(CachedListTest, EnableLoadsExistingRecordsIntoMemory) {
  seedPeople();
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
  EXPECT_TRUE(has(Serial.output(), "INFO:List cached ->people [5 records, " + std::to_string(recordBytes("people")) + " bytes]"));
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_EQ(findNames("people", "{}"), everyone);
}

TEST_F(CachedListTest, EnableTwiceIsHarmless) {
  seedPeople();
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_EQ(db.getCachedListCount(), 1);
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
  EXPECT_EQ(db.getRecordCount("people"), 5);
}

TEST_F(CachedListTest, EnableTrimsListName) {
  seedPeople();
  EXPECT_TRUE(db.enableCachedList("  people "));
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_TRUE(db.disableCachedList(" people"));
  EXPECT_FALSE(db.isListCached("people"));
}

TEST_F(CachedListTest, DisableRequiresAnEnabledList) {
  EXPECT_FALSE(db.disableCachedList("ghost"));
  seedPeople();
  EXPECT_FALSE(db.disableCachedList("people"));  // exists but never enabled
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.disableCachedList("people"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  EXPECT_FALSE(db.disableCachedList("people"));  // already disabled
  // still a perfectly good file stored list
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_EQ(findNames("people", "{}"), everyone);
}

TEST_F(CachedListTest, DisabledListStaysOnFileUntilEnabledAgain) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.disableCachedList("people"));
  ASSERT_TRUE(add("people", R"({"name":"frank"})"));
  EXPECT_EQ(db.getRecordCount("people"), 6);
  EXPECT_FALSE(db.isListCached("people"));  // reads/writes do not bring it back
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(db.getRecordCount("people"), 6);
}

// ---------------------------------------------------- reads from memory ----

TEST_F(CachedListTest, ReadsOfCachedListDoNotTouchTheFile) {
  seedPeople();
  ASSERT_TRUE(db.createList("plain"));
  ASSERT_TRUE(add("plain", R"({"name":"x"})"));
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_EQ(findNames("people", R"({"age":{"$gt":36}})"), (Names{"bob", "carol"}));
  EXPECT_EQ(findNames("people", R"({"name":"dave"})"), (Names{"dave"}));
  // the file based list cannot be read
  EXPECT_EQ(db.getRecordCount("plain"), -1);
  JsonDocument result;
  EXPECT_EQ(db.getRecords("plain", "{}", &result), -1);
}

TEST_F(CachedListTest, CachedReadsMatchFileReadsForEveryFilter) {
  seedPeople();
  const char* filters[] = {
      "{}",
      R"({"age":43})",
      R"({"temp":23.4})",
      R"({"name":"carol"})",
      R"({"active":false})",
      R"({"name":"zed"})",
      R"({"age":"30"})",
      R"({"name":30})",
      R"({"salary":100})",
      R"({"address.city":"BLR","age":43})",
      R"({"age":43,"address.city":"BLR"})",
      R"({"age":30,"address.city":"BLR","active":true})",
      R"({"tags.x":"a"})",
      R"({"name.first":"a"})",
      R"({"age.0.x":1})",
      R"({"address.city":"BLR"})",
      R"({"address.pin":110001})",
      R"({"tags.0":"a"})",
      R"({"scores.1":20})",
      R"({"age":{"$gt":36}})",
      R"({"age":{"$gte":36}})",
      R"({"age":{"$lt":30}})",
      R"({"age":{"$lte":30}})",
      R"({"temp":{"$gte":25.8}})",
      R"({"age":{"$gt":25,"$lt":40}})",
      R"({"age":{"$gte":30,"$lte":36},"active":true})",
      R"({"age":{"$eq":24}})",
      R"({"name":{"$eq":"erin"}})",
      R"({"active":{"$eq":true}})",
      R"({"age":{"$eq":24,"$gt":30}})",
      R"({"age":{"$ne":30}})",
      R"({"name":{"$gt":1}})",
      R"({"scores":{"$eleMatch":{"$gt":55}}})",
      R"({"tags":{"$eleMatch":{"$eq":"b"}}})",
      R"({"tags":{"$eleMatch":{"$eq":"zzz"}}})",
      R"({"tags":["a","b"]})",
      R"({"address":{"city":"BLR"}})",
      R"({"age":null})",
  };
  std::vector<Names> fromFile;
  std::vector<int> countFromFile;
  for (const char* f : filters) {
    int n = 0;
    fromFile.push_back(findNames("people", f, &n));
    countFromFile.push_back(n);
  }
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.isListCached("people"));
  SPIFFS.failOpen("r");  // proves every answer below comes from memory
  for (size_t i = 0; i < fromFile.size(); i++) {
    int n = 0;
    EXPECT_EQ(findNames("people", filters[i], &n), fromFile[i]) << filters[i];
    EXPECT_EQ(n, countFromFile[i]) << filters[i];
  }
}

TEST_F(CachedListTest, CachedEqualityMatchesHaveFileSemantics) {
  ASSERT_TRUE(db.createList("nums"));
  ASSERT_TRUE(add("nums", R"({"name":"int","v":5})"));
  ASSERT_TRUE(add("nums", R"({"name":"float","v":5.5})"));
  ASSERT_TRUE(add("nums", R"({"name":"zero","v":0})"));
  ASSERT_TRUE(add("nums", R"({"name":"negzero","v":-0.0})"));
  ASSERT_TRUE(add("nums", R"({"name":"str","v":"5"})"));
  ASSERT_TRUE(add("nums", R"({"name":"bool","v":true})"));
  ASSERT_TRUE(add("nums", R"({"name":"null","v":null})"));
  ASSERT_TRUE(add("nums", R"({"name":"dotted","a.b":1})"));
  ASSERT_TRUE(add("nums", R"({"name":"nested","a":{"b":1}})"));
  ASSERT_TRUE(add("nums", R"({"name":"int2","v":5})"));
  const char* filters[] = {
      R"({"v":5})", R"({"v":5.0})", R"({"v":5.5})", R"({"v":0})", R"({"v":-0.0})", R"({"v":0.0})",
      R"({"v":"5"})", R"({"v":true})", R"({"v":false})", R"({"v":null})", R"({"a.b":1})", R"({"a":{"b":1}})",
      R"({"v":{"$eq":5}})", R"({"v":{"$eq":"5"}})", R"({"v":{"$eq":true}})", R"({"name":"int2","v":5})",
      R"({"v":5,"name":"float"})",
  };
  std::vector<Names> fromFile;
  for (const char* f : filters) fromFile.push_back(findNames("nums", f));
  EXPECT_EQ(fromFile[0], (Names{"int", "int2"}));
  EXPECT_EQ(fromFile[3], (Names{"zero", "negzero"}));
  EXPECT_EQ(fromFile[10], (Names{"nested"}));  // "a.b" is a path, not the literal key
  EXPECT_EQ(fromFile[11], Names{});            // nested object value is not an equality test
  ASSERT_TRUE(db.enableCachedList("nums"));
  SPIFFS.failOpen("r");
  for (size_t i = 0; i < fromFile.size(); i++) {
    EXPECT_EQ(findNames("nums", filters[i]), fromFile[i]) << filters[i];
  }
}

TEST_F(CachedListTest, CachedGetRecordsLimitRowsCapsResultButReportsTotal) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.failOpen("r");
  JsonDocument result;
  EXPECT_EQ(db.getRecords("people", "{}", &result, 2), 5);
  EXPECT_EQ(names(result), (Names{"alice", "bob"}));
  JsonDocument none;
  EXPECT_EQ(db.getRecords("people", "{}", &none, 0), 5);
  EXPECT_EQ(none.size(), 0u);
  JsonDocument first;
  EXPECT_EQ(db.getRecords("people", R"({"active":true})", &first, 1), 3);
  EXPECT_EQ(names(first), (Names{"alice"}));
}

TEST_F(CachedListTest, CachedReadsRejectInvalidFilterJson) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  JsonDocument result;
  EXPECT_EQ(db.getRecords("people", "{not json", &result), -1);
}

TEST_F(CachedListTest, CacheSkipsCorruptAndBlankLinesLikeTheFile) {
  SPIFFS.writeRaw(listPath("raw"), "{\"name\":\"ok1\"}\n\n{broken\n{\"name\":\"ok2\"}\r\n{\"name\":\"to");
  EXPECT_EQ(db.getRecordCount("raw"), 2);
  ASSERT_TRUE(db.enableCachedList("raw"));
  ASSERT_TRUE(db.isListCached("raw"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("raw"), 2);
  EXPECT_EQ(findNames("raw", "{}"), (Names{"ok1", "ok2"}));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)(strlen("{\"name\":\"ok1\"}") + strlen("{\"name\":\"ok2\"}")));
}

TEST_F(CachedListTest, CacheHandlesMoreThan255Records) {
  ASSERT_TRUE(db.createList("big"));
  for (int i = 0; i < 300; i++) ASSERT_TRUE(add("big", R"({"v":1})"));
  ASSERT_TRUE(db.enableCachedList("big"));
  ASSERT_TRUE(db.isListCached("big"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("big"), 300);
  JsonDocument all;
  EXPECT_EQ(db.getRecords("big", R"({"v":1})", &all, 300), 300);
  EXPECT_EQ(all.size(), 300u);
  JsonDocument some;
  EXPECT_EQ(db.getRecords("big", "{}", &some, 256), 300);
  EXPECT_EQ(some.size(), 256u);
}

// ------------------------------------------------- writes keep in step ----

TEST_F(CachedListTest, AddRecordWritesFileAndMemory) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  std::string before = SPIFFS.readRaw(listPath("people"));
  ASSERT_TRUE(add("people", R"({"name":"frank","age":50,"active":true})"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before + "{\"name\":\"frank\",\"age\":50,\"active\":true}\r\n");
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("people"), 6);
  EXPECT_EQ(findNames("people", "{}"), (Names{"alice", "bob", "carol", "dave", "erin", "frank"}));
  EXPECT_EQ(findNames("people", R"({"active":true})"), (Names{"alice", "carol", "erin", "frank"}));
  EXPECT_EQ(findNames("people", R"({"age":50})"), (Names{"frank"}));
}

TEST_F(CachedListTest, AddRecordOnEmptyCachedList) {
  ASSERT_TRUE(db.createList("log"));
  ASSERT_TRUE(db.enableCachedList("log"));
  EXPECT_EQ(db.getRecordCount("log"), 0);
  ASSERT_TRUE(add("log", R"({"name":"first"})"));
  ASSERT_TRUE(add("log", R"({"name":"second"})"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("log", "{}"), (Names{"first", "second"}));
  EXPECT_EQ(findNames("log", R"({"name":"second"})"), (Names{"second"}));
}

TEST_F(CachedListTest, UpdateRewritesFileAndMemory) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_EQ(update("people", R"({"age":30})", R"({"name":"alice","age":31})"), 1);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
  std::string raw = SPIFFS.readRaw(listPath("people"));
  EXPECT_TRUE(has(raw, "{\"name\":\"alice\",\"age\":31}\r\n"));
  EXPECT_FALSE(has(raw, "\"age\":30"));
  SPIFFS.failOpen("r");
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(findNames("people", "{}"), everyone);  // order kept
  EXPECT_EQ(findNames("people", R"({"age":30})"), Names{});
  EXPECT_EQ(findNames("people", R"({"age":31})"), (Names{"alice"}));
  JsonDocument result;
  ASSERT_EQ(db.getRecords("people", R"({"name":"alice"})", &result), 1);
  EXPECT_TRUE(result[0]["temp"].isNull());
}

TEST_F(CachedListTest, UpdateMultipleMatchesInMemory) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_EQ(update("people", R"({"address.city":"DEL"})", R"({"name":"moved","city":"DEL"})"), 2);
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", "{}"), (Names{"alice", "moved", "carol", "dave", "moved"}));
  EXPECT_EQ(findNames("people", R"({"name":"moved"})"), (Names{"moved", "moved"}));
  EXPECT_EQ(findNames("people", R"({"city":"DEL"})"), (Names{"moved", "moved"}));
}

TEST_F(CachedListTest, UpdateNoMatchLeavesMemoryAndFileIntact) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  std::string before = SPIFFS.readRaw(listPath("people"));
  EXPECT_EQ(update("people", R"({"age":99})", R"({"name":"x"})"), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_TRUE(db.isListCached("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", "{}"), everyone);
}

TEST_F(CachedListTest, DeleteRecordsRewritesFileAndMemory) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_EQ(db.deleteRecords("people", R"({"name":"carol"})"), 1);
  EXPECT_FALSE(has(SPIFFS.readRaw(listPath("people")), "carol"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("people"), 4);
  EXPECT_EQ(findNames("people", "{}"), (Names{"alice", "bob", "dave", "erin"}));
  // the in-memory objects were replaced by the rewritten records
  EXPECT_EQ(findNames("people", R"({"active":true})"), (Names{"alice", "erin"}));
  EXPECT_EQ(findNames("people", R"({"name":"erin"})"), (Names{"erin"}));
  EXPECT_EQ(findNames("people", R"({"name":"carol"})"), Names{});
}

TEST_F(CachedListTest, DeleteAllThenAddAgain) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_EQ(db.deleteRecords("people", "{}"), 5);
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(db.getRecordCount("people"), 0);
  ASSERT_TRUE(add("people", R"({"name":"new"})"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", R"({"name":"new"})"), (Names{"new"}));
  EXPECT_EQ(db.getRecordCount("people"), 1);
}

TEST_F(CachedListTest, MixedWritesKeepMemoryEqualToFile) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_EQ(update("people", R"({"name":"alice"})", R"({"name":"ann","age":30})"), 1);
  ASSERT_TRUE(add("people", R"({"name":"frank","age":30})"));
  ASSERT_EQ(db.deleteRecords("people", R"({"name":"bob"})"), 1);
  ASSERT_TRUE(add("people", R"({"name":"gina","age":61})"));
  Names fromFile;
  {
    // read the file directly with a second DB that has no cache enabled
    QuarkDB plain;
    ASSERT_TRUE(plain.init(QUARKDB_SPIFFS_FILE_TYPE));
    JsonDocument result;
    plain.getRecords("people", "{}", &result);
    fromFile = names(result);
  }
  EXPECT_EQ(fromFile, (Names{"ann", "carol", "dave", "erin", "frank", "gina"}));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", "{}"), fromFile);
  EXPECT_EQ(findNames("people", R"({"age":30})"), (Names{"ann", "frank"}));
  EXPECT_EQ(db.getRecordCount("people"), 6);
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
}

TEST_F(CachedListTest, ListsAreCachedIndependently) {
  ASSERT_TRUE(db.createList("a"));
  ASSERT_TRUE(db.createList("b"));
  ASSERT_TRUE(add("a", R"({"name":"in-a"})"));
  ASSERT_TRUE(add("b", R"({"name":"in-b"})"));
  ASSERT_TRUE(db.enableCachedList("a"));
  ASSERT_TRUE(db.enableCachedList("b"));
  EXPECT_EQ(db.getCachedListCount(), 2);
  EXPECT_EQ(db.deleteRecords("a", "{}"), 1);
  ASSERT_TRUE(add("b", R"({"name":"in-b2"})"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("a", "{}"), Names{});
  EXPECT_EQ(findNames("b", "{}"), (Names{"in-b", "in-b2"}));
}

// ------------------------------------------------------ list lifecycle ----

TEST_F(CachedListTest, DeleteListDropsTheCache) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.deleteList("people"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  EXPECT_EQ(db.getRecordCount("people"), -1);
  EXPECT_FALSE(db.disableCachedList("people"));
  // a list created again under the same name starts without cache
  ASSERT_TRUE(db.createList("people"));
  ASSERT_TRUE(add("people", R"({"name":"new"})"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(findNames("people", "{}"), (Names{"new"}));
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.isListCached("people"));
}

TEST_F(CachedListTest, FailedCreateOfExistingListKeepsItsCache) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_FALSE(db.createList("people"));
  EXPECT_TRUE(db.isListCached("people"));
}

// ---------------------------------------------------------- persistence ----

TEST_F(CachedListTest, EnablePersistsAMarkerFileNextToTheList) {
  seedPeople();
  EXPECT_FALSE(SPIFFS.exists(cachePath("people").c_str()));
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(SPIFFS.exists(cachePath("people").c_str()));
  EXPECT_EQ(SPIFFS.readRaw(cachePath("people")), "");
  ASSERT_TRUE(db.enableCachedList("people"));  // no change
  EXPECT_TRUE(SPIFFS.exists(cachePath("people").c_str()));
  ASSERT_TRUE(db.disableCachedList("people"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("people").c_str()));
}

TEST_F(CachedListTest, CacheEnabledSurvivesAReset) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  db.setMaxCachedList(1);
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));  // like a reboot
  // the memory copy is gone and the limits are back to their defaults...
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(db.getMaxCachedList(), __QUARKDB_MAX_CACHED_LISTS__);
  // ...but the list is still enabled: the first access caches it again
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", R"({"age":43})"), (Names{"bob"}));
  SPIFFS.failOpen("r", false);
  // a write after the reset brings it back as well
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  ASSERT_TRUE(add("people", R"({"name":"frank"})"));
  EXPECT_TRUE(db.isListCached("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("people"), 6);
  EXPECT_EQ(findNames("people", R"({"name":"frank"})"), (Names{"frank"}));
}

TEST_F(CachedListTest, DisabledCacheStaysDisabledAfterAReset) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.disableCachedList("people"));
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_FALSE(db.disableCachedList("people"));
}

TEST_F(CachedListTest, SeveralListsAreRestoredAndLimitsStillApply) {
  seedPeople("p1");
  seedPeople("p2");
  seedPeople("p3");
  db.setMaxCachedList(3);
  ASSERT_TRUE(db.enableCachedList("p1"));
  ASSERT_TRUE(db.enableCachedList("p2"));
  ASSERT_TRUE(db.enableCachedList("p3"));
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));  // default limit: 2 lists
  EXPECT_EQ(db.getRecordCount("p1"), 5);
  EXPECT_EQ(db.getRecordCount("p2"), 5);
  EXPECT_EQ(db.getRecordCount("p3"), 5);
  EXPECT_TRUE(db.isListCached("p1"));
  EXPECT_TRUE(db.isListCached("p2"));
  EXPECT_FALSE(db.isListCached("p3"));  // enabled, no slot yet
  EXPECT_EQ(db.getCachedListCount(), 2);
  ASSERT_TRUE(db.disableCachedList("p1"));
  EXPECT_EQ(db.getRecordCount("p3"), 5);
  EXPECT_TRUE(db.isListCached("p3"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)(recordBytes("p2") + recordBytes("p3")));
}

TEST_F(CachedListTest, ListOverTheSizeLimitIsStillEnabledAfterAReset) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  db.setMaxCacheRecordsSize((int)recordBytes("people") - 1);
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_FALSE(db.isListCached("people"));
  db.setMaxCacheRecordsSize((int)recordBytes("people"));
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_TRUE(db.isListCached("people"));
}

TEST_F(CachedListTest, MarkerLeftByAnEarlierRunIsHonoured) {
  // what the flash holds after a run that enabled the cache
  seedPeople();
  SPIFFS.writeRaw(cachePath("people"), "");
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_TRUE(db.disableCachedList("people"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("people").c_str()));
}

TEST_F(CachedListTest, NothingIsScannedOrLoadedAtInit) {
  seedPeople("p1");
  seedPeople("p2");
  ASSERT_TRUE(db.enableCachedList("p1"));
  ASSERT_TRUE(db.enableCachedList("p2"));
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  EXPECT_FALSE(db.isListCached("p1"));
  EXPECT_FALSE(db.isListCached("p2"));
  // only the list that is accessed comes into memory
  EXPECT_EQ(db.getRecordCount("p1"), 5);
  EXPECT_TRUE(db.isListCached("p1"));
  EXPECT_FALSE(db.isListCached("p2"));
  EXPECT_EQ(db.getCachedListCount(), 1);
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("p1"));
}

TEST_F(CachedListTest, DisableWorksBeforeTheFirstAccessAfterAResetWithoutLoading) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  Serial.reset();
  SPIFFS.failOpen("r");  // nothing may be read to disable
  EXPECT_TRUE(db.disableCachedList("people"));  // known from the marker
  SPIFFS.failOpen("r", false);
  EXPECT_EQ(Serial.output().find("INFO:List cached"), std::string::npos);
  EXPECT_FALSE(SPIFFS.exists(cachePath("people").c_str()));
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_FALSE(db.isCachedListEnabled("people"));
}

TEST_F(CachedListTest, EnabledStateIsKnownWithoutLoading) {
  seedPeople();
  EXPECT_FALSE(db.isCachedListEnabled("people"));
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.isCachedListEnabled("people"));
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  Serial.reset();
  SPIFFS.failOpen("r");
  EXPECT_TRUE(db.isCachedListEnabled("people"));  // from the files only
  SPIFFS.failOpen("r", false);
  EXPECT_EQ(Serial.output().find("INFO:List cached"), std::string::npos);
  EXPECT_FALSE(db.isListCached("people"));  // enabled, but not loaded until used
  EXPECT_EQ(db.getCachedListCount(), 0);
  // a marker whose list is gone does not count as enabled
  SPIFFS.writeRaw(cachePath("ghost"), "");
  EXPECT_FALSE(db.isCachedListEnabled("ghost"));
  EXPECT_FALSE(db.isCachedListEnabled("bad name"));
  // an enabled list that does not fit is still enabled
  db.setMaxCachedList(0);
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_TRUE(db.isCachedListEnabled("people"));
  EXPECT_FALSE(db.isListCached("people"));
}

TEST_F(CachedListTest, StaleMarkerWithoutItsListIsHarmless) {
  SPIFFS.writeRaw(cachePath("ghost"), "");
  SPIFFS.writeRaw(cachePath("bad name"), "");
  SPIFFS.writeRaw("/config.cache", "");  // not ours
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(db.getRecordCount("ghost"), -1);
  EXPECT_EQ(db.getRecordCount("bad name"), -1);
  EXPECT_FALSE(db.isListCached("ghost"));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_TRUE(SPIFFS.exists("/config.cache"));
  // creating the list starts without cache: the stale marker is cleared
  ASSERT_TRUE(db.createList("ghost"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("ghost").c_str()));
  ASSERT_TRUE(add("ghost", R"({"name":"x"})"));
  EXPECT_FALSE(db.isListCached("ghost"));
}

// -------------------------------------------------------- heap headroom ----

TEST_F(CachedListTest, ListIsNotLoadedWhenFreeHeapIsTooLow) {
  seedPeople();
  size_t bytes = recordBytes("people");
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__ + bytes);  // less than twice the list
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getRecordCount("people"), 5);  // served from file
  EXPECT_FALSE(db.isListCached("people"));
  // once the heap frees up, the next access loads it (the estimate before
  // reading is based on the file size, which includes the line endings)
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__ + 2 * SPIFFS.readRaw(listPath("people")).size());
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_TRUE(db.isListCached("people"));
}

TEST_F(CachedListTest, HeapCheckOnlyCountsWhatWouldBeRead) {
  ASSERT_TRUE(db.createList("big"));
  for (int i = 0; i < 50; i++) ASSERT_TRUE(add("big", R"({"v":1})"));
  db.setMaxCacheRecordsSize(70);
  // the file is far bigger than the budget, the heap check uses the budget
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__ + 2 * 70);
  ASSERT_TRUE(db.enableCachedList("big"));
  EXPECT_FALSE(db.isListCached("big"));  // over the budget, not the heap
  EXPECT_EQ(db.deleteRecords("big", R"({"v":1})"), 50);
  ASSERT_TRUE(add("big", R"({"v":2})"));
  EXPECT_TRUE(db.isListCached("big"));
}

TEST_F(CachedListTest, AddRecordWithLowHeapTurnsListIntoFileOnly) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.isListCached("people"));
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__ + 10);
  ASSERT_TRUE(add("people", R"({"name":"frank"})"));  // no error
  EXPECT_TRUE(has(Serial.output(), "INFO:Low free heap, list is now file stored only ->people"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  EXPECT_EQ(findNames("people", R"({"name":"frank"})"), (Names{"frank"}));
  EXPECT_FALSE(db.isListCached("people"));
  ESP.reset();
  EXPECT_EQ(db.getRecordCount("people"), 6);
  EXPECT_TRUE(db.isListCached("people"));
}

TEST_F(CachedListTest, RewriteWithLowHeapTurnsListIntoFileOnly) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__ - 1);
  EXPECT_EQ(db.deleteRecords("people", R"({"name":"carol"})"), 1);
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(findNames("people", "{}"), (Names{"alice", "bob", "dave", "erin"}));
  EXPECT_FALSE(db.isListCached("people"));
}

TEST_F(CachedListTest, MarkerOfAnInterruptedSwapIsRestored) {
  // power was lost between removing the list file and installing ".new"
  SPIFFS.writeRaw(newPath("people"), "{\"name\":\"ann\"}\r\n");
  SPIFFS.writeRaw(cachePath("people"), "");
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_TRUE(SPIFFS.exists(cachePath("people").c_str()));
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann"}));
  EXPECT_TRUE(db.isListCached("people"));
}

TEST_F(CachedListTest, DeleteListRemovesTheMarker) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.deleteList("people"));
  EXPECT_TRUE(SPIFFS.paths().empty());
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  ASSERT_TRUE(db.createList("people"));
  EXPECT_FALSE(db.isListCached("people"));
}

TEST_F(CachedListTest, CreateListClearsAnOldMarker) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.remove(listPath("people").c_str());  // list vanished, marker stayed
  ASSERT_TRUE(db.createList("people"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("people").c_str()));
  EXPECT_FALSE(db.isListCached("people"));
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(db.getRecordCount("people"), 0);
  EXPECT_FALSE(db.isListCached("people"));
}

TEST_F(CachedListTest, EnableFailsWhenTheMarkerCannotBeWritten) {
  seedPeople();
  SPIFFS.failOpen("w");
  EXPECT_FALSE(db.enableCachedList("people"));
  EXPECT_TRUE(has(Serial.output(), "ERROR:Could not persist cache setting ->people"));
  SPIFFS.failOpen("w", false);
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_FALSE(db.disableCachedList("people"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("people").c_str()));
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.isListCached("people"));
}

TEST_F(CachedListTest, MarkerFitsTheLongestListName) {
  ASSERT_TRUE(db.createList("abcdefghijkl"));
  EXPECT_EQ(cachePath("abcdefghijkl").size(), fs::MockFS::kMaxPathLen);
  ASSERT_TRUE(db.enableCachedList("abcdefghijkl"));
  EXPECT_TRUE(SPIFFS.exists(cachePath("abcdefghijkl").c_str()));
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  ASSERT_TRUE(add("abcdefghijkl", R"({"x":1})"));
  EXPECT_TRUE(db.isListCached("abcdefghijkl"));
  EXPECT_TRUE(db.deleteList("abcdefghijkl"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

// ------------------------------------------------------------- limits ----

TEST_F(CachedListTest, LimitsAreClampedToSystemLimits) {
  db.setMaxCachedList(__QUARKDB_SYSTEM_MAX_CACHED_LISTS__ + 100);
  EXPECT_EQ(db.getMaxCachedList(), __QUARKDB_SYSTEM_MAX_CACHED_LISTS__);
  EXPECT_TRUE(has(Serial.output(), "WARN:Max cached lists limited to system limit"));
  db.setMaxCacheRecordsSize(__QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__ * 4);
  EXPECT_EQ(db.getMaxCacheRecordsSize(), __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__);
  EXPECT_TRUE(has(Serial.output(), "WARN:Max cache records size limited to system limit"));
  db.setMaxCachedList(-5);
  EXPECT_EQ(db.getMaxCachedList(), 0);
  db.setMaxCacheRecordsSize(-5);
  EXPECT_EQ(db.getMaxCacheRecordsSize(), 0);
  db.setMaxCachedList(1);
  db.setMaxCacheRecordsSize(1000);
  EXPECT_EQ(db.getMaxCachedList(), 1);
  EXPECT_EQ(db.getMaxCacheRecordsSize(), 1000);
}

TEST_F(CachedListTest, ListTooBigForSizeLimitIsEnabledButServedFromFile) {
  seedPeople();
  db.setMaxCacheRecordsSize((int)recordBytes("people") - 1);
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  // works exactly like a file stored list
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_EQ(findNames("people", R"({"age":43})"), (Names{"bob"}));
  EXPECT_FALSE(db.isListCached("people"));
  // raising the limit: the next access brings it into memory
  db.setMaxCacheRecordsSize((int)recordBytes("people"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
}

TEST_F(CachedListTest, AddRecordCrossingSizeLimitTurnsListIntoFileOnly) {
  seedPeople();
  int limit = (int)recordBytes("people") + 20;
  db.setMaxCacheRecordsSize(limit);
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.isListCached("people"));
  // still fits (15 bytes)
  ASSERT_TRUE(add("people", R"({"name":"tiny"})"));
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
  // crosses the limit: no error, the record is on file, the list leaves memory
  ASSERT_TRUE(add("people", R"({"name":"frank","age":50})"));
  EXPECT_TRUE(has(Serial.output(), "INFO:Cache size limit reached, list is now file stored only ->people"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  EXPECT_EQ(lineCount("people"), 7);
  EXPECT_EQ(db.getRecordCount("people"), 7);
  EXPECT_EQ(findNames("people", R"({"name":"frank"})"), (Names{"frank"}));
  EXPECT_FALSE(db.isListCached("people"));  // still too big
  // once it fits again, the next access caches it again
  EXPECT_EQ(db.deleteRecords("people", R"({"name":"bob"})"), 1);
  EXPECT_FALSE(db.isListCached("people"));  // the write itself ran on file
  EXPECT_EQ(db.getRecordCount("people"), 6);
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", "{}"), (Names{"alice", "carol", "dave", "erin", "tiny", "frank"}));
}

TEST_F(CachedListTest, UpdateGrowingRecordsBeyondLimitTurnsListIntoFileOnly) {
  seedPeople();
  db.setMaxCacheRecordsSize((int)recordBytes("people") + 20);
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.isListCached("people"));
  std::string big = "{\"name\":\"carol\",\"bio\":\"" + std::string(200, 'x') + "\"}";
  EXPECT_EQ(update("people", R"({"name":"carol"})", big.c_str()), 1);
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  EXPECT_TRUE(has(SPIFFS.readRaw(listPath("people")), big));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_FALSE(db.isListCached("people"));
  // shrinking it again lets it back in
  EXPECT_EQ(update("people", R"({"name":"carol"})", R"({"name":"carol","age":46})"), 1);
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_TRUE(db.isListCached("people"));
}

TEST_F(CachedListTest, SizeLimitIsSharedAcrossLists) {
  seedPeople("p1");
  seedPeople("p2");
  size_t one = recordBytes("p1");
  db.setMaxCacheRecordsSize((int)(one + one / 2));
  ASSERT_TRUE(db.enableCachedList("p1"));
  ASSERT_TRUE(db.enableCachedList("p2"));
  EXPECT_TRUE(db.isListCached("p1"));
  EXPECT_FALSE(db.isListCached("p2"));
  EXPECT_EQ(db.getCachedListCount(), 1);
  EXPECT_EQ(db.getCacheRecordsSize(), (int)one);
  EXPECT_EQ(findNames("p2", R"({"name":"bob"})"), (Names{"bob"}));  // from file
  EXPECT_FALSE(db.isListCached("p2"));
  // freeing p1 makes room for p2 on its next access
  ASSERT_TRUE(db.disableCachedList("p1"));
  EXPECT_FALSE(db.isListCached("p2"));
  EXPECT_EQ(db.getRecordCount("p2"), 5);
  EXPECT_TRUE(db.isListCached("p2"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)one);
}

TEST_F(CachedListTest, ListCountLimitIsHonoured) {
  seedPeople("p1");
  seedPeople("p2");
  seedPeople("p3");
  db.setMaxCachedList(2);
  ASSERT_TRUE(db.enableCachedList("p1"));
  ASSERT_TRUE(db.enableCachedList("p2"));
  ASSERT_TRUE(db.enableCachedList("p3"));  // enabled, but no slot
  EXPECT_TRUE(db.isListCached("p1"));
  EXPECT_TRUE(db.isListCached("p2"));
  EXPECT_FALSE(db.isListCached("p3"));
  EXPECT_EQ(db.getCachedListCount(), 2);
  EXPECT_EQ(db.getRecordCount("p3"), 5);
  EXPECT_FALSE(db.isListCached("p3"));
  ASSERT_TRUE(db.disableCachedList("p1"));
  EXPECT_EQ(db.getRecordCount("p3"), 5);
  EXPECT_TRUE(db.isListCached("p3"));
  EXPECT_EQ(db.getCachedListCount(), 2);
}

TEST_F(CachedListTest, LoweringLimitsDropsMostRecentlyEnabledListsFirst) {
  seedPeople("p1");
  seedPeople("p2");
  seedPeople("p3");
  db.setMaxCachedList(3);
  ASSERT_TRUE(db.enableCachedList("p1"));
  ASSERT_TRUE(db.enableCachedList("p2"));
  ASSERT_TRUE(db.enableCachedList("p3"));
  ASSERT_EQ(db.getCachedListCount(), 3);
  db.setMaxCachedList(1);
  EXPECT_TRUE(db.isListCached("p1"));
  EXPECT_FALSE(db.isListCached("p2"));
  EXPECT_FALSE(db.isListCached("p3"));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("p1"));
  db.setMaxCacheRecordsSize(0);
  EXPECT_FALSE(db.isListCached("p1"));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(db.getCacheRecordsSize(), 0);
  // dropped lists are still enabled and come back when the limits allow
  db.setMaxCacheRecordsSize(__QUARKDB_MAX_CACHE_RECORDS_SIZE__);
  db.setMaxCachedList(2);
  EXPECT_EQ(db.getRecordCount("p3"), 5);
  EXPECT_EQ(db.getRecordCount("p2"), 5);
  EXPECT_EQ(db.getRecordCount("p1"), 5);
  EXPECT_TRUE(db.isListCached("p3"));
  EXPECT_TRUE(db.isListCached("p2"));
  EXPECT_FALSE(db.isListCached("p1"));
  EXPECT_EQ(db.getCachedListCount(), 2);
}

TEST_F(CachedListTest, ZeroLimitsNeverCacheButNeverFail) {
  seedPeople();
  db.setMaxCachedList(0);
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_TRUE(add("people", R"({"name":"frank"})"));
  EXPECT_EQ(update("people", R"({"name":"frank"})", R"({"name":"fred"})"), 1);
  EXPECT_EQ(db.deleteRecords("people", R"({"name":"fred"})"), 1);
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_FALSE(db.isListCached("people"));
}

TEST_F(CachedListTest, LoadingAnOversizedListReadsAtMostTheBudget) {
  ASSERT_TRUE(db.createList("big"));
  for (int i = 0; i < 50; i++) ASSERT_TRUE(add("big", R"({"v":1})"));
  db.setMaxCacheRecordsSize(70);  // ten records
  ASSERT_TRUE(db.enableCachedList("big"));
  EXPECT_FALSE(db.isListCached("big"));
  EXPECT_EQ(db.getRecordCount("big"), 50);
  EXPECT_EQ(db.getCacheRecordsSize(), 0);  // nothing left half loaded
  EXPECT_EQ(db.deleteRecords("big", "{}"), 50);
  EXPECT_EQ(db.getRecordCount("big"), 0);
  EXPECT_TRUE(db.isListCached("big"));
}

// ------------------------------------------------------- failure paths ----

TEST_F(CachedListTest, FailedRewriteLeavesMemoryCopyUntouched) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.failOpen("w");
  EXPECT_EQ(update("people", R"({"name":"alice"})", R"({"name":"ann"})"), -1);
  EXPECT_EQ(db.deleteRecords("people", "{}"), -1);
  SPIFFS.failOpen("w", false);
  EXPECT_TRUE(db.isListCached("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_EQ(findNames("people", R"({"name":"alice"})"), (Names{"alice"}));
}

TEST_F(CachedListTest, FailedAppendOpenKeepsMemoryCopy) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.failOpen("a");
  EXPECT_FALSE(add("people", R"({"name":"lost"})"));
  SPIFFS.failOpen("a", false);
  // nothing reached the file, so the memory copy is still right
  EXPECT_TRUE(db.isListCached("people"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_EQ(findNames("people", R"({"name":"lost"})"), Names{});
  EXPECT_EQ(findNames("people", "{}"), everyone);
}

TEST_F(CachedListTest, InterruptedAppendDropsMemoryCopyAndReloadsFromFile) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.powerLossAfterOpen("a");  // open works, the write does not
  EXPECT_FALSE(add("people", R"({"name":"lost"})"));
  EXPECT_FALSE(db.isListCached("people"));  // file may hold a partial line
  SPIFFS.powerOn();
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(findNames("people", R"({"name":"lost"})"), Names{});
  ASSERT_TRUE(add("people", R"({"name":"frank"})"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", "{}"), (Names{"alice", "bob", "carol", "dave", "erin", "frank"}));
}

TEST_F(CachedListTest, PowerLossDuringAppendLosesOnlyThatRecord) {
  ASSERT_TRUE(db.createList("log"));
  ASSERT_TRUE(db.enableCachedList("log"));
  ASSERT_TRUE(add("log", R"({"name":"first"})"));
  SPIFFS.powerLossAfterOpen("a");
  EXPECT_FALSE(add("log", R"({"name":"lost"})"));
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));  // cache still enabled after the reboot
  ASSERT_TRUE(add("log", R"({"name":"third"})"));
  EXPECT_TRUE(db.isListCached("log"));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("log", "{}"), (Names{"first", "third"}));
}

TEST_F(CachedListTest, TornAppendIsHandledWithCache) {
  ASSERT_TRUE(db.createList("log"));
  ASSERT_TRUE(add("log", R"({"name":"first"})"));
  SPIFFS.writeRaw(listPath("log"), SPIFFS.readRaw(listPath("log")) + R"({"name":"to)");
  ASSERT_TRUE(db.enableCachedList("log"));
  EXPECT_EQ(db.getRecordCount("log"), 1);
  ASSERT_TRUE(add("log", R"({"name":"second"})"));
  EXPECT_EQ(findNames("log", "{}"), (Names{"first", "second"}));
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("log"), 2);
}

TEST_F(CachedListTest, PowerLossWhileInstallingRewriteRollsForwardIntoCache) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  update("people", R"({"name":"alice"})", R"({"name":"ann"})");
  EXPECT_FALSE(db.isListCached("people"));  // memory no longer trusted
  ASSERT_TRUE(SPIFFS.exists(newPath("people").c_str()));
  // power back without a reboot: the next access installs ".new" and loads it
  SPIFFS.powerOn();
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann", "bob", "carol", "dave", "erin"}));
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
  EXPECT_EQ(db.getCacheRecordsSize(), (int)recordBytes("people"));
}

TEST_F(CachedListTest, PowerLossWhileWritingTempFileKeepsMemoryCopy) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.powerLossAfterOpen("w");
  EXPECT_EQ(update("people", R"({"name":"alice"})", R"({"name":"ann"})"), -1);
  SPIFFS.powerOn();
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
}

TEST_F(CachedListTest, EnableRecoversAnInterruptedSwap) {
  SPIFFS.writeRaw(newPath("people"), "{\"name\":\"ann\"}\r\n{\"name\":\"bob\"}\r\n");
  EXPECT_TRUE(db.enableCachedList("people"));
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_TRUE(SPIFFS.exists(listPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
  SPIFFS.failOpen("r");
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann", "bob"}));
}

TEST_F(CachedListTest, FailedDeleteListKeepsCacheEnabledAndReloads) {
  seedPeople();
  ASSERT_TRUE(db.enableCachedList("people"));
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  EXPECT_FALSE(db.deleteList("people"));
  EXPECT_FALSE(db.isListCached("people"));  // file is half erased, memory dropped
  SPIFFS.powerOn();
  // still enabled: the next access caches whatever survived on file
  int count = db.getRecordCount("people");
  EXPECT_GE(count, 0);
  EXPECT_LT(count, 5);
  EXPECT_TRUE(db.isListCached("people"));
  Names fromMemory = findNames("people", "{}");
  EXPECT_EQ((int)fromMemory.size(), count);
  ASSERT_TRUE(db.disableCachedList("people"));
  EXPECT_EQ(findNames("people", "{}"), fromMemory);  // same as the file
  EXPECT_TRUE(db.deleteList("people"));
}

TEST_F(CachedListTest, CacheStatusReport) {
  std::string status = db.getCacheStatus().c_str();
  EXPECT_EQ(status, "Cache status [max lists : " + std::to_string(__QUARKDB_MAX_CACHED_LISTS__) +
                        ", max records size : " + std::to_string(__QUARKDB_MAX_CACHE_RECORDS_SIZE__) +
                        " bytes, cached lists : 0, cached records size : 0 bytes]");
  seedPeople("p1");
  seedPeople("p2");
  db.setMaxCachedList(1);
  ASSERT_TRUE(db.enableCachedList("p1"));
  ASSERT_TRUE(db.enableCachedList("p2"));  // no slot: enabled, file only
  status = db.getCacheStatus().c_str();
  EXPECT_EQ(status, "Cache status [max lists : 1, max records size : " + std::to_string(__QUARKDB_MAX_CACHE_RECORDS_SIZE__) +
                        " bytes, cached lists : 1, cached records size : " + std::to_string(recordBytes("p1")) + " bytes]" +
                        "\np1 : cached [5 records, " + std::to_string(recordBytes("p1")) + " bytes]" +
                        "\np2 : enabled, file stored only");
  // the CLI shows the same text
  Serial.reset();
  Serial.feed("QUARKDB>show cache\n");
  db.processSerialCommand();
  EXPECT_NE(Serial.output().find(status), std::string::npos) << Serial.output();
}

TEST_F(CachedListTest, RejectsCompactAndTimestampLists) {
  ASSERT_TRUE(db.createList("compact", true));
  ASSERT_TRUE(db.createTimedList("timed"));
  EXPECT_TRUE(add("compact", R"({"n":1})"));
  EXPECT_TRUE(add("timed", R"({"_ts":1793640967000,"n":1})"));

  EXPECT_FALSE(db.enableCachedList("compact"));
  EXPECT_FALSE(db.enableCachedList("timed"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("compact").c_str()));
  EXPECT_FALSE(SPIFFS.exists(cachePath("timed").c_str()));
  EXPECT_FALSE(db.isCachedListEnabled("compact"));
  EXPECT_FALSE(db.isCachedListEnabled("timed"));

  // Even with a stale marker on flash, non-plain lists are never cached
  SPIFFS.writeRaw(cachePath("compact"), "");
  SPIFFS.writeRaw(cachePath("timed"), "");
  EXPECT_FALSE(db.isCachedListEnabled("compact"));
  EXPECT_FALSE(db.isCachedListEnabled("timed"));
  EXPECT_EQ(db.getRecordCount("compact"), 1);
  EXPECT_EQ(db.getRecordCount("timed"), 1);
  EXPECT_FALSE(db.isListCached("compact"));
  EXPECT_FALSE(db.isListCached("timed"));
  EXPECT_EQ(db.getCachedListCount(), 0);
}

TEST_F(CachedListTest, AggregatesStreamFromFileEvenWhenCached) {
  seedPeople("people");
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.isListCached("people"));

  // Aggregates work normally and match the file data
  double sum = 0;
  EXPECT_EQ(db.getAggregate("people", "{}", "age", SUM, &sum), 5);
  EXPECT_DOUBLE_EQ(sum, 179.0);
  JsonDocument grouped;
  EXPECT_EQ(db.getAggregateByGroup("people", "{}", "age", "address.city", MAX, &grouped), 3);
  EXPECT_EQ(grouped["BLR"], 46);
  EXPECT_EQ(grouped["DEL"], 43);
  EXPECT_EQ(grouped["MUM"], 24);

  // With SPIFFS reads failing, cached reads still come from memory while
  // aggregates stream from SPIFFS and fail cleanly
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_EQ(db.getAggregate("people", "{}", "age", SUM, &sum), -1);
  EXPECT_EQ(db.getAggregateByGroup("people", "{}", "age", "address.city", MAX, &grouped), -1);
  SPIFFS.failOpen("r", false);
}

TEST_F(CachedListTest, BatchAddRecordsKeepsCacheInSync) {
  ASSERT_TRUE(db.createList("log"));
  ASSERT_TRUE(db.enableCachedList("log"));
  ASSERT_TRUE(db.isListCached("log"));

  JsonDocument batch;
  deserializeJson(batch, R"([{"name":"a","n":1},"not-an-obj",{"name":"b","n":2}])");
  EXPECT_EQ(db.addRecords("log", batch.as<JsonArray>()), 2);
  EXPECT_TRUE(db.isListCached("log"));

  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecordCount("log"), 2);
  EXPECT_EQ(findNames("log", "{}"), (Names{"a", "b"}));
  SPIFFS.failOpen("r", false);

  // Exceeding the cache byte limit drops from memory without failing addRecords
  db.setMaxCacheRecordsSize(40);
  JsonDocument batch2;
  deserializeJson(batch2, R"([{"name":"c","n":3},{"name":"d","n":4}])");
  EXPECT_EQ(db.addRecords("log", batch2.as<JsonArray>()), 2);
  EXPECT_FALSE(db.isListCached("log"));
  EXPECT_EQ(db.getRecordCount("log"), 4);
}

TEST_F(CachedListTest, ImportListAndImportAllClearCache) {
  seedPeople("people");
  ASSERT_TRUE(db.enableCachedList("people"));
  ASSERT_TRUE(db.isListCached("people"));

  // importList replaces "people" -> unloads and removes .cache marker
  SPIFFS.writeRaw("/imp.jsonl", "{\"name\":\"zoe\",\"age\":20}\r\n");
  EXPECT_TRUE(db.importList("people", "/imp.jsonl", false));
  EXPECT_FALSE(db.isListCached("people"));
  EXPECT_FALSE(db.isCachedListEnabled("people"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("people").c_str()));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(findNames("people", "{}"), (Names{"zoe"}));

  // Export, then add a cached extra list and re-import the archive
  ASSERT_TRUE(db.createList("keep"));
  ASSERT_TRUE(add("keep", R"({"name":"k1"})"));
  ASSERT_TRUE(db.exportAll("/all.dm"));
  ASSERT_TRUE(db.enableCachedList("keep"));
  ASSERT_TRUE(db.createList("extra"));
  ASSERT_TRUE(add("extra", R"({"name":"e1"})"));
  ASSERT_TRUE(db.enableCachedList("extra"));
  ASSERT_TRUE(db.isListCached("keep"));
  ASSERT_TRUE(db.isListCached("extra"));

  // importAll removes extra and replaces keep -> both caches and markers gone
  EXPECT_TRUE(db.importAll("/all.dm"));
  EXPECT_FALSE(db.isListCached("keep"));
  EXPECT_FALSE(db.isCachedListEnabled("keep"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("keep").c_str()));
  EXPECT_FALSE(db.isListCached("extra"));
  EXPECT_FALSE(db.isCachedListEnabled("extra"));
  EXPECT_FALSE(SPIFFS.exists(cachePath("extra").c_str()));
  EXPECT_EQ(db.getCachedListCount(), 0);
  EXPECT_EQ(findNames("keep", "{}"), (Names{"k1"}));
}

class CachedCloudSyncTest : public CloudSyncTest {};

TEST_F(CachedCloudSyncTest, RestoreFromCloudReloadsCacheAndKeepsItEnabled) {
  ASSERT_TRUE(db.createList("notes"));
  ASSERT_TRUE(add("notes", R"({"name":"local1"})"));
  ASSERT_TRUE(db.enableCachedList("notes"));
  ASSERT_TRUE(db.isListCached("notes"));
  ASSERT_TRUE(db.enableListSync("notes"));

  ASSERT_TRUE(enableSync());
  ASSERT_EQ(connectAndSync(), 1);
  cloudSends(statusJson("notes", inst("notes").c_str(), 0));

  EXPECT_EQ(db.restoreFromCloud("notes"), 1);
  cloudSends(snapshotJson("notes", inst("notes").c_str(), 4, 0, true, R"([{"name":"cloud1"},{"name":"cloud2"}])"));

  // the old memory copy is dropped, the setting is kept
  EXPECT_FALSE(db.isListCached("notes"));
  EXPECT_TRUE(db.isCachedListEnabled("notes"));
  EXPECT_TRUE(SPIFFS.exists(cachePath("notes").c_str()));
  EXPECT_EQ(db.getCachedListCount(), 0);
  // the next access loads the restored records
  EXPECT_EQ(findNames("notes", "{}"), (Names{"cloud1", "cloud2"}));
  EXPECT_TRUE(db.isListCached("notes"));
  EXPECT_EQ(db.getRecordCount("notes"), 2);
}

// Flash formatted while running: the restored list is still cached, also
// after the next reset
TEST_F(CachedCloudSyncTest, RestoreAfterRuntimeFormatWritesTheCacheMarkerAgain) {
  ASSERT_TRUE(db.createList("notes"));
  ASSERT_TRUE(add("notes", R"({"name":"local1"})"));
  ASSERT_TRUE(db.enableCachedList("notes"));
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("notes"));
  ASSERT_EQ(connectAndSync(), 1);
  SPIFFS.reset();
  ASSERT_EQ(db.restoreFromCloud("notes"), 1);
  ASSERT_TRUE(cloudSends(snapshotJson("notes", "c1", 4, 0, true, R"([{"name":"cloud1"}])")));
  EXPECT_EQ(findNames("notes", "{}"), (Names{"cloud1"}));
  EXPECT_TRUE(SPIFFS.exists(cachePath("notes").c_str()));
  mqtt.disconnect();
  reboot();
  EXPECT_TRUE(db.isCachedListEnabled("notes"));
}
