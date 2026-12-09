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

// Tests for the serial command-line interface (QUARKDB> commands).
#include "test_helpers.h"

class CommandLineTest : public QuarkDBTest {
 protected:
  // Sends one line over the mocked Serial and returns everything printed.
  std::string cli(const std::string& line) {
    Serial.reset();
    Serial.feed(line + "\n");
    db.processSerialCommand();
    return Serial.output();
  }
  static bool has(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
  }
};

TEST_F(CommandLineTest, NoInputDoesNothing) {
  Serial.reset();
  db.processSerialCommand();
  EXPECT_EQ(Serial.output(), "");
}

TEST_F(CommandLineTest, RequiresPrefix) {
  EXPECT_TRUE(has(cli("db.create(\"x\")"), "Add \"QUARKDB>\" at start"));
}

TEST_F(CommandLineTest, EmptyLineIsRejected) {
  EXPECT_TRUE(has(cli(""), "Empty command"));
}

TEST_F(CommandLineTest, CreateAndDeleteList) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\")"), "Successfully created ->people"));
  EXPECT_TRUE(SPIFFS.exists(listPath("people").c_str()));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\")"), "Failed to create ->people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.delete(\"people\")"), "Successfully deleted ->people"));
  EXPECT_FALSE(SPIFFS.exists(listPath("people").c_str()));
  EXPECT_TRUE(has(cli("QUARKDB>db.delete(\"people\")"), "Failed to delete ->people"));
}

TEST_F(CommandLineTest, CreateValidation) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(people)"), "Enclose list name in double quotes"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"\")"), "Empty List Name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"bad name\")"), "alphanumeric"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"x\""), "Use valid command"));
}

TEST_F(CommandLineTest, InvalidRoot) {
  EXPECT_TRUE(has(cli("QUARKDB>foo.create(\"x\")"), "ERROR:Invalid command -> foo"));
}

TEST_F(CommandLineTest, AddFindCount) {
  cli("QUARKDB>db.create(\"people\")");
  EXPECT_TRUE(has(cli("QUARKDB>db.people.add({\"name\":\"alice\",\"age\":30})"), "Successfully added to ->people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.add({\"name\":\"bob\",\"age\":43})"), "Successfully added to ->people"));

  std::string count = cli("QUARKDB>db.people.count()");
  EXPECT_TRUE(has(count, "Total Count -> 2")) << count;

  std::string found = cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 35}})");
  EXPECT_TRUE(has(found, "\"bob\"")) << found;
  EXPECT_FALSE(has(found, "\"alice\"")) << found;
  EXPECT_TRUE(has(found, "1/1 Records Retrieved")) << found;
}

TEST_F(CommandLineTest, AddValidation) {
  cli("QUARKDB>db.create(\"people\")");
  EXPECT_TRUE(has(cli("QUARKDB>db.people.add(\"x\")"), "Add valid json object"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.add({bad})"), "ERROR: Invalid json"));
  EXPECT_TRUE(has(cli("QUARKDB>db.ghost.add({\"a\":1})"), "Failed to add into ->ghost"));
}

TEST_F(CommandLineTest, FindOnMissingListReportsError) {
  EXPECT_TRUE(has(cli("QUARKDB>db.ghost.find({})"), "ERROR: Error reading list->ghost"));
  EXPECT_TRUE(has(cli("QUARKDB>db.ghost.count()"), "ERROR: Could not read list"));
}

TEST_F(CommandLineTest, UpdateCommand) {
  seedPeople();
  std::string out = cli(
      "QUARKDB>db.people.update({ \"filter\" : {\"age\" : 30} , \"updateObj\" : {\"age\" : 31 , \"name\" : \"ann\"} })");
  EXPECT_TRUE(has(out, "Results Updated Count [1]")) << out;
  EXPECT_EQ(findNames("people", R"({"age":31})"), (Names{"ann"}));
}

TEST_F(CommandLineTest, UpdateCommandRequiresFilterAndUpdateObj) {
  seedPeople();
  EXPECT_TRUE(has(cli("QUARKDB>db.people.update({\"filter\":{\"age\":30}})"), "Please pass filter and updateObj"));
  EXPECT_TRUE(has(cli("QUARKDB>db.ghost.update({\"filter\":{},\"updateObj\":{}})"), "ERROR: Could not update list"));
}

TEST_F(CommandLineTest, DeleteRecordsCommand) {
  seedPeople();
  std::string out = cli("QUARKDB>db.people.delete({\"active\":true})");
  EXPECT_TRUE(has(out, "Results Deleted Count [3]")) << out;
  EXPECT_EQ(db.getRecordCount("people"), 2);
}

TEST_F(CommandLineTest, ShowLists) {
  EXPECT_TRUE(has(cli("QUARKDB>show lists"), "No Lists Found"));
  cli("QUARKDB>db.create(\"alpha\")");
  cli("QUARKDB>db.create(\"beta\")");
  std::string out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "Lists found are..\nalpha\nbeta")) << out;
}

TEST_F(CommandLineTest, ShowListsIgnoresForeignFiles) {
  SPIFFS.writeRaw("/config.json", "{}");
  cli("QUARKDB>db.create(\"alpha\")");
  std::string out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "alpha"));
  EXPECT_FALSE(has(out, "config"));
}

TEST_F(CommandLineTest, SetMaxRecords) {
  EXPECT_TRUE(has(cli("QUARKDB>set max_records=10"), "Successfully set"));
  EXPECT_TRUE(has(cli("QUARKDB>set max_records=abc"), "ERROR:Invalid value"));
  EXPECT_TRUE(has(cli("QUARKDB>set max_record_size=900"), "Successfully set"));
  EXPECT_TRUE(has(cli("QUARKDB>set max_record_size=-1"), "ERROR:Invalid value"));
  cli("QUARKDB>db.create(\"people\")");
  EXPECT_TRUE(has(cli("QUARKDB>db.people.count()"), "max records set : 10, max single record size set : 900"));
}

TEST_F(CommandLineTest, SetMaxRecordsLimitsFindOutput) {
  seedPeople();
  cli("QUARKDB>set max_records=2");
  std::string out = cli("QUARKDB>db.people.find({})");
  EXPECT_TRUE(has(out, "2/5 Records Retrieved")) << out;
  EXPECT_TRUE(has(out, "\"bob\""));
  EXPECT_FALSE(has(out, "\"carol\""));
}

TEST_F(CommandLineTest, UnknownListOperation) {
  cli("QUARKDB>db.create(\"people\")");
  EXPECT_TRUE(has(cli("QUARKDB>db.people.drop({})"), "Invalid Command"));
}

TEST_F(CommandLineTest, ListNamesStartingWithKeywordsWork) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"createdItems\")"), "Successfully created ->createdItems"));
  EXPECT_TRUE(has(cli("QUARKDB>db.createdItems.add({\"a\":1})"), "Successfully added to ->createdItems"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"deleted\")"), "Successfully created ->deleted"));
  EXPECT_TRUE(has(cli("QUARKDB>db.deleted.add({\"a\":1})"), "Successfully added to ->deleted"));
  EXPECT_TRUE(has(cli("QUARKDB>db.deleted.count()"), "Total Count -> 1"));
  EXPECT_TRUE(has(cli("QUARKDB>db.deleted.delete({\"a\":1})"), "Results Deleted Count [1]"));
  EXPECT_EQ(db.getRecordCount("createdItems"), 1);
}

TEST_F(CommandLineTest, ListsNamedLikeKeywordsWork) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"create\")"), "Successfully created ->create"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create.add({\"a\":1})"), "Successfully added to ->create"));
  EXPECT_EQ(db.getRecordCount("create"), 1);
  EXPECT_TRUE(has(cli("QUARKDB>db.delete(\"create\")"), "Successfully deleted ->create"));
}

TEST_F(CommandLineTest, ShowListsHidesTempFiles) {
  cli("QUARKDB>db.create(\"alpha\")");
  SPIFFS.writeRaw(tmpPath("alpha"), "");   // leftovers from an interrupted rewrite
  SPIFFS.writeRaw(newPath("alpha"), "");
  std::string out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "Lists found are..\nalpha")) << out;
  EXPECT_FALSE(has(out, "alpha\nalpha")) << out;
}

TEST_F(CommandLineTest, CreateRejectsListNameLongerThan12) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"abcdefghijklm\")"), "1 to 12 alphanumeric"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

// ------------------------------------------------- timestamp lists (CLI) --

class TimestampCommandLineTest : public CommandLineTest {
 protected:
  void seedSeries() {
    ASSERT_TRUE(has(cli("QUARKDB>db.create(\"series\", true)"), "Successfully created ->series (timestamp)"));
    ASSERT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640969000,\"id\":\"r2\"})"), "Successfully added"));
    ASSERT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640967000,\"id\":\"r0\"})"), "Successfully added"));
    ASSERT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640971000,\"id\":\"r4\"})"), "Successfully added"));
    ASSERT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640968000,\"id\":\"r1\"})"), "Successfully added"));
    ASSERT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640970000,\"id\":\"r3\"})"), "Successfully added"));
  }
  // Order in which the given ids appear in the output (-1 when missing)
  static std::vector<int> positions(const std::string& out, std::initializer_list<const char*> ids) {
    std::vector<int> v;
    for (const char* id : ids) {
      size_t p = out.find(std::string("\"") + id + "\"");
      v.push_back(p == std::string::npos ? -1 : static_cast<int>(p));
    }
    return v;
  }
  static bool ordered(const std::vector<int>& v) {
    for (size_t i = 0; i < v.size(); i++) {
      if (v[i] < 0) return false;
      if (i > 0 && v[i - 1] >= v[i]) return false;
    }
    return true;
  }
};

TEST_F(TimestampCommandLineTest, CreateWithTimestampFlag) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"series\", true)"), "Successfully created ->series (timestamp)"));
  EXPECT_TRUE(db.isTimestampList("series"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"plain\", false)"), "Successfully created ->plain"));
  EXPECT_FALSE(db.isTimestampList("plain"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"other\")"), "Successfully created ->other"));
  EXPECT_FALSE(db.isTimestampList("other"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create( \"spaced\" , true )"), "Successfully created ->spaced (timestamp)"));
  EXPECT_TRUE(db.isTimestampList("spaced"));
}

TEST_F(TimestampCommandLineTest, CreateFlagValidation) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"series\", yes)"), "Timestamp flag must be true or false"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"series\", TRUE)"), "Timestamp flag must be true or false"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"series\", )"), "Timestamp flag must be true or false"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"series\" true)"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(series, true)"), "Enclose list name in double quotes"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"\", true)"), "Empty List Name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"bad name\", true)"), "alphanumeric"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(TimestampCommandLineTest, AddRequiresTimestamp) {
  cli("QUARKDB>db.create(\"series\", true)");
  std::string out = cli("QUARKDB>db.series.add({\"id\":\"x\"})");
  EXPECT_TRUE(has(out, "Failed to add into ->series")) << out;
  EXPECT_TRUE(has(out, "needs a valid \"_ts\"")) << out;
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":\"1793640967000\",\"id\":\"x\"})"), "Failed to add into ->series"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640967000.5,\"id\":\"x\"})"), "Failed to add into ->series"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.count()"), "Total Count -> 0"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640967000,\"id\":\"x\"})"), "Successfully added to ->series"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.count()"), "Total Count -> 1"));
}

TEST_F(TimestampCommandLineTest, AddArrayIsBestEffort) {
  cli("QUARKDB>db.create(\"series\", true)");
  std::string out = cli("QUARKDB>db.series.add([{\"_ts\":1793640968000,\"id\":\"b\"},{\"id\":\"no-ts\"},{\"_ts\":1793640967000,\"id\":\"a\"}])");
  EXPECT_TRUE(has(out, "Partially added 2/3 to ->series")) << out;
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add([{\"_ts\":1793640969000,\"id\":\"c\"}])"), "Successfully added 1/1 to ->series"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add([{\"id\":\"x\"},{\"id\":\"y\"}])"), "Failed to add into ->series"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add([])"), "ERROR: Empty array"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add([{\"_ts\":1}"), "Use valid command"));
  std::string found = cli("QUARKDB>db.series.find({})");
  EXPECT_TRUE(ordered(positions(found, {"a", "b", "c"}))) << found;
  EXPECT_TRUE(has(found, "3/3 Records Retrieved")) << found;
}

TEST_F(TimestampCommandLineTest, AddArrayOnPlainList) {
  cli("QUARKDB>db.create(\"plain\")");
  EXPECT_TRUE(has(cli("QUARKDB>db.plain.add([{\"id\":\"a\"},{\"id\":\"b\"}])"), "Successfully added 2/2 to ->plain"));
  EXPECT_EQ(db.getRecordCount("plain"), 2);
}

TEST_F(TimestampCommandLineTest, FindReturnsTimestampOrder) {
  seedSeries();
  std::string found = cli("QUARKDB>db.series.find({})");
  EXPECT_TRUE(ordered(positions(found, {"r0", "r1", "r2", "r3", "r4"}))) << found;
  EXPECT_TRUE(has(found, "5/5 Records Retrieved")) << found;
}

TEST_F(TimestampCommandLineTest, FindRangeDescending) {
  seedSeries();
  std::string found = cli("QUARKDB>db.series.find({}).range(1793640967000, 1793640971000, -1)");
  EXPECT_TRUE(ordered(positions(found, {"r3", "r2", "r1"}))) << found;
  EXPECT_FALSE(has(found, "\"r0\"")) << found;  // exclusive bounds
  EXPECT_FALSE(has(found, "\"r4\"")) << found;
  EXPECT_TRUE(has(found, "3/3 Records Retrieved")) << found;
}

TEST_F(TimestampCommandLineTest, FindRangeAscendingAndDefaultOrder) {
  seedSeries();
  std::string found = cli("QUARKDB>db.series.find({}).range(1793640967000, 1793640971000, 1)");
  EXPECT_TRUE(ordered(positions(found, {"r1", "r2", "r3"}))) << found;
  found = cli("QUARKDB>db.series.find({}).range(1793640967000, 1793640971000)");
  EXPECT_TRUE(ordered(positions(found, {"r1", "r2", "r3"}))) << found;
  found = cli("QUARKDB>db.series.find( { } ) . range( 1793640967000 , 1793640971000 , -1 )");
  EXPECT_TRUE(has(found, "ERROR:Use valid command")) << found;  // no space before .range
  found = cli("QUARKDB>db.series.find({}).range( 1793640967000 , 1793640971000 , -1 )");
  EXPECT_TRUE(ordered(positions(found, {"r3", "r2", "r1"}))) << found;
}

TEST_F(TimestampCommandLineTest, FindRangeWithFilterAndNegativeStart) {
  seedSeries();
  std::string found = cli("QUARKDB>db.series.find({\"id\":\"r1\"}).range(-1, 9007199254740992, -1)");
  EXPECT_TRUE(has(found, "\"r1\"")) << found;
  EXPECT_TRUE(has(found, "1/1 Records Retrieved")) << found;
  found = cli("QUARKDB>db.series.find({\"id\":\"r1\"}).range(1793640968000, 1793640969000)");
  EXPECT_TRUE(has(found, "0/0 Records Retrieved")) << found;
}

TEST_F(TimestampCommandLineTest, FindRangeValidation) {
  seedSeries();
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(1793640967000)"), "range takes startTimeInMs, endTimeInMs"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range()"), "range takes startTimeInMs, endTimeInMs"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(a, b)"), "range takes startTimeInMs, endTimeInMs"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(1.5, 2)"), "range takes startTimeInMs, endTimeInMs"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(1, 2, -1, 4)"), "range takes startTimeInMs, endTimeInMs"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(1, 2, 0)"), "range order must be 1 (ascending) or -1 (descending)"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(1, 2, desc)"), "range order must be 1 (ascending) or -1 (descending)"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(99999999999999999999, 2)"), "range takes startTimeInMs, endTimeInMs"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(1, 2"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).limit(1, 2)"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).range(1, 2).range(1, 2)"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find(x)"), "Add valid json object with {}"));
}

TEST_F(TimestampCommandLineTest, FindRangeOnPlainOrMissingListFails) {
  cli("QUARKDB>db.create(\"plain\")");
  cli("QUARKDB>db.plain.add({\"_ts\":5})");
  EXPECT_TRUE(has(cli("QUARKDB>db.plain.find({}).range(0, 10)"), "ERROR: Not a timestamp list->plain"));
  EXPECT_TRUE(has(cli("QUARKDB>db.ghost.find({}).range(0, 10)"), "ERROR: Not a timestamp list->ghost"));
}

TEST_F(TimestampCommandLineTest, FindStillHandlesParenthesesInsideJsonStrings) {
  cli("QUARKDB>db.create(\"series\", true)");
  cli("QUARKDB>db.series.add({\"_ts\":1793640967000,\"id\":\"a(b)\"})");
  std::string found = cli("QUARKDB>db.series.find({\"id\":\"a(b)\"}).range(0, 1793640967001, 1)");
  EXPECT_TRUE(has(found, "a(b)")) << found;
  EXPECT_TRUE(has(found, "1/1 Records Retrieved")) << found;
  found = cli("QUARKDB>db.series.find({\"id\":\"a(b)\"})");
  EXPECT_TRUE(has(found, "1/1 Records Retrieved")) << found;
}

TEST_F(TimestampCommandLineTest, SetMaxRecordsLimitsRangeOutput) {
  seedSeries();
  cli("QUARKDB>set max_records=2");
  std::string found = cli("QUARKDB>db.series.find({}).range(0, 9007199254740992, -1)");
  EXPECT_TRUE(has(found, "2/5 Records Retrieved")) << found;
  EXPECT_TRUE(ordered(positions(found, {"r4", "r3"}))) << found;
  EXPECT_FALSE(has(found, "\"r2\"")) << found;
}

TEST_F(TimestampCommandLineTest, UpdateAndDeleteOnTimestampList) {
  seedSeries();
  // without "_ts": fields replaced in place, "_ts" kept
  std::string out = cli("QUARKDB>db.series.update({ \"filter\" : {\"id\" : \"r1\"} , \"updateObj\" : {\"id\" : \"r1\", \"note\" : \"checked\"} })");
  EXPECT_TRUE(has(out, "Results Updated Count [1]")) << out;
  std::string found = cli("QUARKDB>db.series.find({\"note\" : \"checked\"})");
  EXPECT_TRUE(has(found, "\"_ts\": 1793640968000")) << found;
  // with "_ts": the single match moves
  out = cli("QUARKDB>db.series.update({ \"filter\" : {\"id\" : \"r1\"} , \"updateObj\" : {\"_ts\" : 1793640972000, \"id\" : \"r1-moved\"} })");
  EXPECT_TRUE(has(out, "Results Updated Count [1]")) << out;
  found = cli("QUARKDB>db.series.find({})");
  EXPECT_TRUE(ordered(positions(found, {"r0", "r2", "r3", "r4", "r1-moved"}))) << found;
  // with "_ts" and several matches: refused
  out = cli("QUARKDB>db.series.update({ \"filter\" : {} , \"updateObj\" : {\"_ts\" : 1793640972000, \"id\" : \"all\"} })");
  EXPECT_TRUE(has(out, "ERROR: Could not update list")) << out;
  EXPECT_TRUE(has(out, "Selector matches 5 records")) << out;
  // without "_ts" and several matches: fine
  out = cli("QUARKDB>db.series.update({ \"filter\" : {\"id\" : {\"$eq\" : \"r0\"}} , \"updateObj\" : {\"id\" : \"r0\"} })");
  EXPECT_TRUE(has(out, "Results Updated Count [1]")) << out;
  out = cli("QUARKDB>db.series.update({ \"filter\" : {} , \"updateObj\" : {\"id\" : \"same\"} })");
  EXPECT_TRUE(has(out, "Results Updated Count [5]")) << out;
  EXPECT_TRUE(has(cli("QUARKDB>db.series.count()"), "Total Count -> 5"));
  // an invalid "_ts" is refused
  out = cli("QUARKDB>db.series.update({ \"filter\" : {\"id\" : \"same\"} , \"updateObj\" : {\"_ts\" : \"soon\"} })");
  EXPECT_TRUE(has(out, "ERROR: Could not update list")) << out;
  found = cli("QUARKDB>db.series.find({})");
  const char* stamps[] = {"1793640967000", "1793640969000", "1793640970000", "1793640971000", "1793640972000"};
  size_t last = 0;
  for (const char* stamp : stamps) {
    size_t pos = found.find(std::string("\"_ts\": ") + stamp);
    EXPECT_NE(pos, std::string::npos) << found;
    EXPECT_GT(pos, last) << found;
    last = pos;
  }
  EXPECT_TRUE(has(cli("QUARKDB>db.series.delete({\"_ts\":{\"$lt\":1793640970000}})"), "Results Deleted Count [2]"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.count()"), "Total Count -> 3"));
}

TEST_F(TimestampCommandLineTest, EmptyRecordsAreRefused) {
  seedSeries();
  std::string out = cli("QUARKDB>db.series.add({\"_ts\":1793640975000})");
  EXPECT_TRUE(has(out, "Failed to add into ->series")) << out;
  EXPECT_TRUE(has(out, "needs at least one field besides \"_ts\"")) << out;
  out = cli("QUARKDB>db.series.update({ \"filter\" : {\"id\" : \"r1\"} , \"updateObj\" : {} })");
  EXPECT_TRUE(has(out, "ERROR: Could not update list")) << out;
  EXPECT_TRUE(has(out, "Update needs at least one field besides \"_ts\"")) << out;
  out = cli("QUARKDB>db.series.update({ \"filter\" : {\"id\" : \"r1\"} , \"updateObj\" : {\"_ts\" : 1793640968000} })");
  EXPECT_TRUE(has(out, "ERROR: Could not update list")) << out;
  EXPECT_TRUE(has(cli("QUARKDB>db.series.count()"), "Total Count -> 5"));
  std::string found = cli("QUARKDB>db.series.find({\"id\" : \"r1\"})");
  EXPECT_TRUE(has(found, "1/1 Records Retrieved")) << found;
}

TEST_F(TimestampCommandLineTest, SetMaxRecordsLimitsAdds) {
  cli("QUARKDB>set max_records=2");
  cli("QUARKDB>db.create(\"series\", true)");
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640967000,\"id\":\"a\"})"), "Successfully added"));
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640968000,\"id\":\"b\"})"), "Successfully added"));
  std::string out = cli("QUARKDB>db.series.add({\"_ts\":1793640969000,\"id\":\"c\"})");
  EXPECT_TRUE(has(out, "Failed to add into ->series")) << out;
  EXPECT_TRUE(has(out, "List full, max records 2")) << out;
  EXPECT_TRUE(has(cli("QUARKDB>db.series.add({\"_ts\":1793640968000,\"id\":\"b2\"})"), "Successfully added"));  // replacement
  EXPECT_TRUE(has(cli("QUARKDB>db.series.count()"), "Total Count -> 2"));
  cli("QUARKDB>db.create(\"plain\")");
  out = cli("QUARKDB>db.plain.add([{\"id\":\"a\"},{\"id\":\"b\"},{\"id\":\"c\"}])");
  EXPECT_TRUE(has(out, "Partially added 2/3 to ->plain")) << out;
  EXPECT_TRUE(has(cli("QUARKDB>db.plain.add({\"id\":\"d\"})"), "Failed to add into ->plain"));
  EXPECT_TRUE(has(cli("QUARKDB>set max_records=5"), "Successfully set"));
  EXPECT_TRUE(has(cli("QUARKDB>db.plain.add({\"id\":\"d\"})"), "Successfully added"));
  EXPECT_EQ(db.getRecordCount("plain"), 3);
}

TEST_F(TimestampCommandLineTest, ShowListsMarksTimestampLists) {
  cli("QUARKDB>db.create(\"plain\")");
  cli("QUARKDB>db.create(\"series\", true)");
  std::string out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "Lists found are..\nplain\nseries (timestamp)")) << out;
  EXPECT_FALSE(has(out, "plain (timestamp)")) << out;
  cli("QUARKDB>db.delete(\"series\")");
  out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "Lists found are..\nplain")) << out;
  EXPECT_FALSE(has(out, "series")) << out;
}

TEST_F(TimestampCommandLineTest, ShowListsIgnoresOrphanMarker) {
  SPIFFS.writeRaw(tsMarkerPath("orphan"), "");
  EXPECT_TRUE(has(cli("QUARKDB>show lists"), "No Lists Found"));
}

TEST_F(TimestampCommandLineTest, DeleteListRemovesMarker) {
  cli("QUARKDB>db.create(\"series\", true)");
  EXPECT_TRUE(has(cli("QUARKDB>db.delete(\"series\")"), "Successfully deleted ->series"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}
