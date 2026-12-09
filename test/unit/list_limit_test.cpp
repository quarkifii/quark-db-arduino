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


// Tests for the max list count: QuarkDB::setMaxListCount() bounds how many
// lists the DB may hold (createList, importList, importAll) and how many
// exportAll bundles, up to the hard __QUARKDB_MAX_EXPORT_LISTS__ limit of
// the archive format, and "set max_list_count=" on the CLI.
#include "test_helpers.h"

#include <utils/format_utils.h>

class ListLimitTest : public QuarkDBTest {
 protected:
  void createLists(int count, const std::string& prefix = "l") {
    for (int i = 0; i < count; i++) ASSERT_TRUE(db.createList((prefix + std::to_string(i)).c_str(), i % 2 == 0)) << i;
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

TEST_F(ListLimitTest, DefaultAndClamping) {
  EXPECT_EQ(db.getMaxListCount(), __QUARKDB_MAX_LIST_COUNT__);
  EXPECT_GT(__QUARKDB_MAX_EXPORT_LISTS__, __QUARKDB_MAX_LIST_COUNT__);
  db.setMaxListCount(5);
  EXPECT_EQ(db.getMaxListCount(), 5);
  db.setMaxListCount(0);
  EXPECT_EQ(db.getMaxListCount(), 1);
  db.setMaxListCount(-3);
  EXPECT_EQ(db.getMaxListCount(), 1);
  db.setMaxListCount(__QUARKDB_MAX_EXPORT_LISTS__ * 10);
  EXPECT_EQ(db.getMaxListCount(), __QUARKDB_MAX_EXPORT_LISTS__);
}

TEST_F(ListLimitTest, CreateListStopsAtTheLimit) {
  db.setMaxListCount(3);
  createLists(3);
  Serial.reset();
  EXPECT_FALSE(db.createList("l3"));
  EXPECT_FALSE(db.createList("l4", true));
  EXPECT_TRUE(has(Serial.output(), "List limit of 3 reached")) << Serial.output();
  EXPECT_FALSE(SPIFFS.exists(listPath("l3").c_str()));
  // deleting one makes room again; raising the limit too
  EXPECT_TRUE(db.deleteList("l0"));
  EXPECT_TRUE(db.createList("l3"));
  EXPECT_FALSE(db.createList("l4"));
  db.setMaxListCount(4);
  EXPECT_TRUE(db.createList("l4"));
  EXPECT_FALSE(db.createList("l5"));
}

TEST_F(ListLimitTest, InterruptedListCountsTowardsTheLimit) {
  db.setMaxListCount(2);
  ASSERT_TRUE(db.createList("a"));
  SPIFFS.writeRaw(newPath("b"), "{\"x\":1}\r\n");  // a rewrite interrupted mid-swap is still a list
  EXPECT_FALSE(db.createList("c"));
  EXPECT_EQ(db.getRecordCount("b"), 1);
}

TEST_F(ListLimitTest, CliSetMaxListCount) {
  EXPECT_TRUE(has(cli("QUARKDB>set max_list_count=2"), "Successfully set to 2"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"a\")"), "Successfully created ->a"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"b\", true)"), "Successfully created ->b"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"c\")"), "Failed to create ->c"));
  EXPECT_TRUE(has(cli("QUARKDB>set max_list_count=abc"), "ERROR:Invalid value"));
  EXPECT_TRUE(has(cli("QUARKDB>set max_list_count=0"), "Successfully set to 1"));
  EXPECT_TRUE(has(cli("QUARKDB>set max_list_count=999999"), "Successfully set to " + std::to_string(__QUARKDB_MAX_EXPORT_LISTS__)));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"c\")"), "Successfully created ->c"));
  EXPECT_EQ(db.getMaxListCount(), __QUARKDB_MAX_LIST_COUNT__);  // the CLI setting lives in the parser and processors
}

TEST_F(ListLimitTest, ImportListCreatingANewListStopsAtTheLimitButReplacingDoesNot) {
  db.setMaxListCount(2);
  seedPeople();
  ASSERT_TRUE(db.exportList("people", "/p.jsonl", false));
  ASSERT_TRUE(db.createList("other"));
  Serial.reset();
  EXPECT_FALSE(db.importList("third", "/p.jsonl", false));
  EXPECT_TRUE(has(Serial.output(), "List limit of 2 reached")) << Serial.output();
  EXPECT_FALSE(SPIFFS.exists(listPath("third").c_str()));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("third").c_str()));
  EXPECT_TRUE(db.importList("other", "/p.jsonl", false));  // replaces, count unchanged
  EXPECT_EQ(db.getRecordCount("other"), 5);
}

TEST_F(ListLimitTest, ExportAllAndImportAllRespectTheSetting) {
  createLists(4);
  ASSERT_TRUE(db.exportAll("/four.dm"));
  db.setMaxListCount(3);
  Serial.reset();
  EXPECT_FALSE(db.exportAll("/again.dm"));  // a DB with more lists than the setting
  EXPECT_TRUE(has(Serial.output(), "Too many lists to export, at most 3")) << Serial.output();
  EXPECT_FALSE(SPIFFS.exists("/again.dm"));
  Serial.reset();
  EXPECT_FALSE(db.importAll("/four.dm"));   // an archive with more lists than the setting
  EXPECT_TRUE(has(Serial.output(), "too many lists, at most 3")) << Serial.output();
  EXPECT_EQ(db.getRecordCount("l3"), 0);    // nothing touched
  for (int i = 0; i < 4; i++) EXPECT_FALSE(SPIFFS.exists(tmpPath("l" + std::to_string(i)).c_str()));
  ASSERT_TRUE(db.deleteList("l3"));
  EXPECT_TRUE(db.exportAll("/three.dm"));
  db.setMaxListCount(4);
  EXPECT_TRUE(db.importAll("/four.dm"));
  EXPECT_EQ(db.getRecordCount("l3"), 0);
  // importAll replaces the whole DB, so an archive within the setting imports
  // even when the DB currently holds more lists than the setting
  db.setMaxListCount(10);
  createLists(3, "extra");
  db.setMaxListCount(3);
  EXPECT_TRUE(db.importAll("/three.dm"));
  EXPECT_EQ(db.getRecordCount("extra0"), -1);
  EXPECT_EQ(db.getRecordCount("l2"), 0);
}
