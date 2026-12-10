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

// ------------------------------------------------------------ aggregate ------

TEST_F(CommandLineTest, AggregateEachType) {
  seedPeople();
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\")"), "46\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"MIN\" , \"age\")"), "24\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"SUM\" , \"age\")"), "179\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"AVG\" , \"age\")"), "35.80\r\n");   // always two decimals
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"age\")"), "5\r\n");
}

TEST_F(CommandLineTest, AggregateWithSelector) {
  seedPeople();
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 30 }}).aggregate(\"MAX\" , \"age\")"), "46\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 30 }}).aggregate(\"MIN\" , \"age\")"), "36\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 30 }}).aggregate(\"SUM\" , \"age\")"), "125\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 30 }}).aggregate(\"COUNT\" , \"age\")"), "3\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 30 }}).aggregate(\"AVG\" , \"age\")"), "41.67\r\n");   // 41.666.. rounded
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"address.city\" : \"BLR\"}).aggregate(\"SUM\" , \"age\")"), "76\r\n");
}

TEST_F(CommandLineTest, AggregateFloatsAndPaths) {
  seedPeople();
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"temp\")"), "26.10\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"MIN\" , \"temp\")"), "23.40\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"SUM\" , \"temp\")"), "126\r\n");   // 126.0000019 in single precision: whole number, no decimals
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"AVG\" , \"temp\")"), "25.20\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"address.pin\")"), "560002\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"SUM\" , \"scores[0]\")"), "165\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"scores[2]\")"), "1\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"tags[0]\")"), "4\r\n");   // strings count
}

TEST_F(CommandLineTest, AggregateTypeNameIsCaseInsensitiveAndSpacingIsFlexible) {
  seedPeople();
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"max\",\"age\")"), "46\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate( \"Sum\" ,  \"age\" )"), "179\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}) .aggregate (\"MIN\" , \"age\")"), "24\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find( {} ).aggregate(\"COUNT\" , \" age \")"), "5\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"age\")   "), "5\r\n");
}

TEST_F(CommandLineTest, AggregateNoMatchingValue) {
  seedPeople();
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"age\" : 99}).aggregate(\"MAX\" , \"age\")"),
            "No matching record with numeric element ->age\r\n");
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"AVG\" , \"name\")"), "No matching record with numeric element ->name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MIN\" , \"nope\")"), "No matching record with numeric element ->nope"));
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"age\" : 99}).aggregate(\"SUM\" , \"age\")"), "0\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({\"age\" : 99}).aggregate(\"COUNT\" , \"age\")"), "0\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"SUM\" , \"name\")"), "0\r\n");
}

TEST_F(CommandLineTest, AggregateOnEmptyList) {
  cli("QUARKDB>db.create(\"empty\")");
  EXPECT_EQ(cli("QUARKDB>db.empty.find({}).aggregate(\"COUNT\" , \"v\")"), "0\r\n");
  EXPECT_TRUE(has(cli("QUARKDB>db.empty.find({}).aggregate(\"MAX\" , \"v\")"), "No matching record"));
}

TEST_F(CommandLineTest, AggregateNegativeValues) {
  cli("QUARKDB>db.create(\"neg\")");
  cli("QUARKDB>db.neg.add({\"v\" : -1.5})");
  cli("QUARKDB>db.neg.add({\"v\" : -4})");
  EXPECT_EQ(cli("QUARKDB>db.neg.find({}).aggregate(\"MIN\" , \"v\")"), "-4\r\n");
  EXPECT_EQ(cli("QUARKDB>db.neg.find({}).aggregate(\"MAX\" , \"v\")"), "-1.50\r\n");
  EXPECT_EQ(cli("QUARKDB>db.neg.find({}).aggregate(\"SUM\" , \"v\")"), "-5.50\r\n");
  EXPECT_EQ(cli("QUARKDB>db.neg.find({}).aggregate(\"AVG\" , \"v\")"), "-2.75\r\n");
}

TEST_F(CommandLineTest, AggregateRoundsToTwoDecimals) {
  cli("QUARKDB>db.create(\"r\")");
  cli("QUARKDB>db.r.add({\"v\" : 1})");
  cli("QUARKDB>db.r.add({\"v\" : 2})");
  cli("QUARKDB>db.r.add({\"v\" : 2})");
  EXPECT_EQ(cli("QUARKDB>db.r.find({}).aggregate(\"AVG\" , \"v\")"), "1.67\r\n");
  cli("QUARKDB>db.r.add({\"v\" : 0.125})");
  EXPECT_EQ(cli("QUARKDB>db.r.find({\"v\" : {\"$lt\" : 1}}).aggregate(\"MAX\" , \"v\")"), "0.13\r\n");
  EXPECT_EQ(cli("QUARKDB>db.r.find({}).aggregate(\"SUM\" , \"v\")"), "5.13\r\n");   // 5.125
  cli("QUARKDB>db.r.add({\"v\" : 23.1})");
  EXPECT_EQ(cli("QUARKDB>db.r.find({\"v\" : {\"$gt\" : 3}}).aggregate(\"MAX\" , \"v\")"), "23.10\r\n");
}

TEST_F(CommandLineTest, AggregateIgnoresMaxRecordsLimit) {
  seedPeople();
  cli("QUARKDB>set max_records=2");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"age\")"), "5\r\n");
  EXPECT_EQ(cli("QUARKDB>db.people.find({}).aggregate(\"SUM\" , \"age\")"), "179\r\n");
}

TEST_F(CommandLineTest, AggregateFilterMayContainParenthesesInStrings) {
  cli("QUARKDB>db.create(\"p\")");
  cli("QUARKDB>db.p.add({\"name\" : \"a(b)\" , \"v\" : 1})");
  cli("QUARKDB>db.p.add({\"name\" : \"c)(d\" , \"v\" : 2})");
  cli("QUARKDB>db.p.add({\"name\" : \"e\" , \"v\" : 4})");
  EXPECT_EQ(cli("QUARKDB>db.p.find({\"name\" : \"a(b)\"}).aggregate(\"SUM\" , \"v\")"), "1\r\n");
  EXPECT_EQ(cli("QUARKDB>db.p.find({\"name\" : \"c)(d\"}).aggregate(\"SUM\" , \"v\")"), "2\r\n");
  EXPECT_EQ(cli("QUARKDB>db.p.find({}).aggregate(\"SUM\" , \"v\")"), "7\r\n");
  // plain find handles them too
  std::string found = cli("QUARKDB>db.p.find({\"name\" : \"a(b)\"})");
  EXPECT_TRUE(has(found, "1/1 Records Retrieved")) << found;
}

TEST_F(CommandLineTest, AggregateErrors) {
  seedPeople();
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MEDIAN\" , \"age\")"), "ERROR:Invalid aggregate type ->MEDIAN"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"\" , \"age\")"), "ERROR:Invalid aggregate type ->"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"\")"), "ERROR:Empty aggregate element"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"  \")"), "ERROR:Empty aggregate element"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\")"), "ERROR:Use aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate()"), "ERROR:Use aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\" , \"extra\")"), "ERROR:Use aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(MAX , \"age\")"), "ERROR:Use aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" \"age\")"), "ERROR:Use aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\",)"), "ERROR:Use aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age)"), "ERROR:Use aggregate("));   // unterminated string
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\""), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).sum(\"age\")"), "ERROR:Only .aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).groupBy(\"age\")"), "ERROR:Only .aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({})x"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}) extra()"), "ERROR:Only .aggregate("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find(x).aggregate(\"MAX\" , \"age\")"), "Add valid json object"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({bad}).aggregate(\"MAX\" , \"age\")"), "ERROR: Error reading list->people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.ghost.find({}).aggregate(\"MAX\" , \"age\")"), "ERROR: Error reading list->ghost"));
}

TEST_F(CommandLineTest, PlainFindStillWorksAfterAggregateSupport) {
  seedPeople();
  std::string found = cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 35}})");
  EXPECT_TRUE(has(found, "\"bob\"")) << found;
  EXPECT_TRUE(has(found, "3/3 Records Retrieved")) << found;
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({\"age\" : 30}"), "Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find(\"x\")"), "Add valid json object"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({bad})"), "ERROR: Invalid filter"));
}

// ------------------------------------------------------------- group by ------

TEST_F(CommandLineTest, AggregateGroupByPrintsOneObjectInAnArray) {
  seedPeople();
  std::string out = cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 22 }}).aggregate(\"MAX\" , \"age\").groupBy(\"address.city\")");
  EXPECT_TRUE(has(out, "\"BLR\": 46")) << out;
  EXPECT_TRUE(has(out, "\"DEL\": 43")) << out;
  EXPECT_TRUE(has(out, "\"MUM\": 24")) << out;
  // [{ ... }] with the groups in first-seen order
  EXPECT_EQ(out.find('['), 0u);
  EXPECT_LT(out.find('{'), out.find("\"BLR\""));
  EXPECT_LT(out.find("\"BLR\""), out.find("\"DEL\""));
  EXPECT_LT(out.find("\"DEL\""), out.find("\"MUM\""));
  EXPECT_LT(out.find("\"MUM\""), out.find('}'));
  EXPECT_LT(out.find('}'), out.find(']'));
  EXPECT_EQ(out.find(']'), out.size() - 3);   // followed by println's "\r\n"
}

TEST_F(CommandLineTest, AggregateGroupByEachType) {
  seedPeople();
  std::string out = cli("QUARKDB>db.people.find({}).aggregate(\"MIN\" , \"age\").groupBy(\"address.city\")");
  EXPECT_TRUE(has(out, "\"BLR\": 30")) << out;
  EXPECT_TRUE(has(out, "\"DEL\": 36")) << out;
  out = cli("QUARKDB>db.people.find({}).aggregate(\"SUM\" , \"age\").groupBy(\"address.city\")");
  EXPECT_TRUE(has(out, "\"BLR\": 76")) << out;
  EXPECT_TRUE(has(out, "\"DEL\": 79")) << out;
  EXPECT_TRUE(has(out, "\"MUM\": 24")) << out;
  out = cli("QUARKDB>db.people.find({}).aggregate(\"AVG\" , \"age\").groupBy(\"address.city\")");
  EXPECT_TRUE(has(out, "\"BLR\": 38")) << out;
  EXPECT_TRUE(has(out, "\"DEL\": 39.5")) << out;
  out = cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"age\").groupBy(\"address.city\")");
  EXPECT_TRUE(has(out, "\"BLR\": 2")) << out;
  EXPECT_TRUE(has(out, "\"DEL\": 2")) << out;
  EXPECT_TRUE(has(out, "\"MUM\": 1")) << out;
}

TEST_F(CommandLineTest, AggregateGroupByNonStringKeysAndSelector) {
  seedPeople();
  std::string out = cli("QUARKDB>db.people.find({\"active\" : true}).aggregate(\"SUM\" , \"age\").groupBy(\"address.city\")");
  EXPECT_TRUE(has(out, "\"BLR\": 76")) << out;
  EXPECT_TRUE(has(out, "\"DEL\": 36")) << out;
  EXPECT_FALSE(has(out, "MUM")) << out;
  out = cli("QUARKDB>db.people.find({}).aggregate(\"SUM\" , \"age\").groupBy(\"active\")");
  EXPECT_TRUE(has(out, "\"true\": 112")) << out;
  EXPECT_TRUE(has(out, "\"false\": 67")) << out;
  out = cli("QUARKDB>db.people.find({}).aggregate(\"COUNT\" , \"name\").groupBy(\"scores[0]\")");
  EXPECT_TRUE(has(out, "\"10\": 1")) << out;
  EXPECT_TRUE(has(out, "\"99\": 1")) << out;
}

TEST_F(CommandLineTest, AggregateGroupByWithNoGroupsPrintsEmptyObject) {
  seedPeople();
  std::string out = cli("QUARKDB>db.people.find({\"age\" : 99}).aggregate(\"MAX\" , \"age\").groupBy(\"address.city\")");
  EXPECT_TRUE(has(out, "{}")) << out;
  EXPECT_EQ(out.find('['), 0u);
  out = cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy(\"address\")");   // object key: skipped
  EXPECT_TRUE(has(out, "{}")) << out;
}

TEST_F(CommandLineTest, AggregateGroupBySpacing) {
  seedPeople();
  std::string out = cli("QUARKDB>db.people.find({}).aggregate(\"MAX\",\"age\") .groupBy ( \" address.city \" ) ");
  EXPECT_TRUE(has(out, "\"BLR\": 46")) << out;
}

TEST_F(CommandLineTest, AggregateGroupByErrors) {
  seedPeople();
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy()"), "ERROR:Use groupBy("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy(city)"), "ERROR:Use groupBy("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy(\"a\" , \"b\")"), "ERROR:Use groupBy("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy(\"\")"), "ERROR:Empty group by element"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy(\"a\").groupBy(\"b\")"), "ERROR:Nothing can follow groupBy("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy(\"a\") x"), "ERROR:Use valid command"));   // must end with )
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy(\"a\") x()"), "ERROR:Nothing can follow groupBy("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").group(\"a\")"), "ERROR:Only .groupBy("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").aggregate(\"MIN\" , \"age\")"), "ERROR:Only .groupBy("));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MAX\" , \"age\").groupBy(\"a\""), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.find({}).aggregate(\"MEDIAN\" , \"age\").groupBy(\"a\")"), "ERROR:Invalid aggregate type ->MEDIAN"));
  EXPECT_TRUE(has(cli("QUARKDB>db.ghost.find({}).aggregate(\"MAX\" , \"age\").groupBy(\"a\")"), "ERROR: Error reading list->ghost"));
}

// ------------------------------------------------- timestamp lists (CLI) --

class TimestampCommandLineTest : public CommandLineTest {
 protected:
  void seedSeries() {
    ASSERT_TRUE(has(cli("QUARKDB>db.createTimedList(\"series\")"), "Successfully created ->series [timestamp]"));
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

TEST_F(TimestampCommandLineTest, CreateWithTimedListCommand) {
  EXPECT_TRUE(has(cli("QUARKDB>db.createTimedList(\"series\")"), "Successfully created ->series [timestamp]"));
  EXPECT_TRUE(db.isTimestampList("series"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"plain\", false)"), "Successfully created ->plain"));
  EXPECT_FALSE(db.isTimestampList("plain"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"other\")"), "Successfully created ->other"));
  EXPECT_FALSE(db.isTimestampList("other"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"compact\", true)"), "Successfully created ->compact [compact]"));
  EXPECT_FALSE(db.isTimestampList("compact"));
  EXPECT_TRUE(has(cli("QUARKDB>db.createTimedList( \"spaced\" )"), "Successfully created ->spaced [timestamp]"));
  EXPECT_TRUE(db.isTimestampList("spaced"));
}

TEST_F(TimestampCommandLineTest, CreateTimedListValidation) {
  EXPECT_TRUE(has(cli("QUARKDB>db.createTimedList(\"series\", true)"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.createTimedList(\"series\" true)"), "ERROR:Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.createTimedList(series)"), "Enclose list name in double quotes"));
  EXPECT_TRUE(has(cli("QUARKDB>db.createTimedList(\"\")"), "Empty List Name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.createTimedList(\"bad name\")"), "alphanumeric"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(TimestampCommandLineTest, AddRequiresTimestamp) {
  cli("QUARKDB>db.createTimedList(\"series\")");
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
  cli("QUARKDB>db.createTimedList(\"series\")");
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
  EXPECT_TRUE(has(cli("QUARKDB>db.series.find({}).limit(1, 2)"), "ERROR:Only .aggregate("));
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
  cli("QUARKDB>db.createTimedList(\"series\")");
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
  cli("QUARKDB>db.createTimedList(\"series\")");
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
  cli("QUARKDB>db.create(\"comp\", true)");
  cli("QUARKDB>db.createTimedList(\"series\")");
  std::string out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "Lists found are..\nplain\ncomp [compact]\nseries [timestamp]") ||
              (has(out, "\nplain") && has(out, "\ncomp [compact]") && has(out, "\nseries [timestamp]"))) << out;
  EXPECT_FALSE(has(out, "plain [timestamp]")) << out;
  EXPECT_FALSE(has(out, "comp [timestamp]")) << out;
  cli("QUARKDB>db.delete(\"series\")");
  out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "plain") && has(out, "comp [compact]")) << out;
  EXPECT_FALSE(has(out, "series")) << out;
}

TEST_F(TimestampCommandLineTest, ShowListsIgnoresOrphanMarker) {
  SPIFFS.writeRaw(tsMarkerPath("orphan"), "");
  EXPECT_TRUE(has(cli("QUARKDB>show lists"), "No Lists Found"));
}

TEST_F(TimestampCommandLineTest, DeleteListRemovesMarker) {
  cli("QUARKDB>db.createTimedList(\"series\")");
  EXPECT_TRUE(has(cli("QUARKDB>db.delete(\"series\")"), "Successfully deleted ->series"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

// ------------------------------------------------------------ cache ------

TEST_F(CommandLineTest, EnableAndDisableCache) {
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache(\"people\")"), "Failed to enable cache ->people"));
  cli("QUARKDB>db.create(\"people\")");
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache(\"people\")"), "Successfully enabled cache ->people"));
  EXPECT_TRUE(db.isListCached("people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.add({\"name\":\"alice\",\"age\":30})"), "Successfully added to ->people"));

  std::string count = cli("QUARKDB>db.people.count()");
  EXPECT_TRUE(has(count, "Total Count -> 1")) << count;
  EXPECT_TRUE(has(count, "[cached]")) << count;

  SPIFFS.failOpen("r");  // served from memory
  std::string found = cli("QUARKDB>db.people.find({\"age\" : 30})");
  EXPECT_TRUE(has(found, "\"alice\"")) << found;
  EXPECT_TRUE(has(found, "1/1 Records Retrieved")) << found;
  EXPECT_TRUE(has(found, "[cached]")) << found;
  SPIFFS.failOpen("r", false);

  EXPECT_TRUE(has(cli("QUARKDB>db.disableCache(\"people\")"), "Successfully disabled cache ->people"));
  EXPECT_FALSE(db.isListCached("people"));
  count = cli("QUARKDB>db.people.count()");
  EXPECT_TRUE(has(count, "Total Count -> 1")) << count;
  EXPECT_FALSE(has(count, "[cached]")) << count;
  EXPECT_TRUE(has(cli("QUARKDB>db.disableCache(\"people\")"), "Failed to disable cache ->people"));
}

TEST_F(CommandLineTest, CacheCommandValidation) {
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache(people)"), "Enclose list name in double quotes"));
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache(\"\")"), "Empty List Name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache(\"bad name\")"), "alphanumeric"));
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache(\"x\""), "Use valid command"));
  EXPECT_TRUE(has(cli("QUARKDB>db.disableCache(\"bad name\")"), "alphanumeric"));
  EXPECT_TRUE(has(cli("QUARKDB>db.disableCache(x)"), "Enclose list name in double quotes"));
  EXPECT_EQ(db.getCachedListCount(), 0);
}

TEST_F(CommandLineTest, SetCacheLimits) {
  EXPECT_TRUE(has(cli("QUARKDB>db.setMaxCachedList(1)"), "Successfully set max cached lists -> 1"));
  EXPECT_EQ(db.getMaxCachedList(), 1);
  EXPECT_TRUE(has(cli("QUARKDB>db.setMaxCacheRecordsSize(2048)"), "Successfully set max cache records size -> 2048 bytes"));
  EXPECT_EQ(db.getMaxCacheRecordsSize(), 2048);
  EXPECT_TRUE(has(cli("QUARKDB>db.setMaxCachedList(abc)"), "ERROR:Invalid value"));
  EXPECT_TRUE(has(cli("QUARKDB>db.setMaxCachedList(-1)"), "ERROR:Invalid value"));
  EXPECT_TRUE(has(cli("QUARKDB>db.setMaxCachedList()"), "ERROR:Invalid value"));
  EXPECT_TRUE(has(cli("QUARKDB>db.setMaxCacheRecordsSize(\"2048\")"), "ERROR:Invalid value"));
  EXPECT_TRUE(has(cli("QUARKDB>db.setMaxCacheRecordsSize(2048"), "Use valid command"));
  EXPECT_EQ(db.getMaxCachedList(), 1);
  EXPECT_EQ(db.getMaxCacheRecordsSize(), 2048);
  // values above the system limit are clamped, not rejected
  std::string out = cli("QUARKDB>db.setMaxCachedList(99999)");
  EXPECT_TRUE(has(out, "Successfully set max cached lists -> " + std::to_string(__QUARKDB_SYSTEM_MAX_CACHED_LISTS__))) << out;
  EXPECT_EQ(db.getMaxCachedList(), __QUARKDB_SYSTEM_MAX_CACHED_LISTS__);
  out = cli("QUARKDB>db.setMaxCacheRecordsSize(99999999999999)");
  EXPECT_TRUE(has(out, "Successfully set max cache records size -> " + std::to_string(__QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__))) << out;
  EXPECT_EQ(db.getMaxCacheRecordsSize(), __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__);
}

TEST_F(CommandLineTest, ShowCache) {
  std::string out = cli("QUARKDB>show cache");
  EXPECT_TRUE(has(out, "Cache status [max lists : " + std::to_string(__QUARKDB_MAX_CACHED_LISTS__) +
                            ", max records size : " + std::to_string(__QUARKDB_MAX_CACHE_RECORDS_SIZE__) +
                            " bytes, cached lists : 0, cached records size : 0 bytes]")) << out;
  seedPeople();
  cli("QUARKDB>db.enableCache(\"people\")");
  out = cli("QUARKDB>show cache");
  EXPECT_TRUE(has(out, "cached lists : 1")) << out;
  EXPECT_TRUE(has(out, "people : cached [5 records, " + std::to_string(db.getCacheRecordsSize()) + " bytes]")) << out;
  cli("QUARKDB>db.setMaxCacheRecordsSize(10)");
  out = cli("QUARKDB>show cache");
  EXPECT_TRUE(has(out, "cached lists : 0")) << out;
  EXPECT_TRUE(has(out, "people : enabled, file stored only")) << out;
}

TEST_F(CommandLineTest, CacheLimitReachedByCliAddIsNotAnError) {
  cli("QUARKDB>db.create(\"log\")");
  cli("QUARKDB>db.setMaxCacheRecordsSize(30)");
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache(\"log\")"), "Successfully enabled cache ->log"));
  EXPECT_TRUE(has(cli("QUARKDB>db.log.add({\"n\":1})"), "Successfully added to ->log"));
  EXPECT_TRUE(has(cli("QUARKDB>db.log.add({\"n\":2})"), "Successfully added to ->log"));
  EXPECT_TRUE(has(cli("QUARKDB>db.log.add({\"n\":3})"), "Successfully added to ->log"));
  EXPECT_TRUE(has(cli("QUARKDB>db.log.add({\"n\":4})"), "Successfully added to ->log"));
  EXPECT_TRUE(has(cli("QUARKDB>db.log.add({\"n\":5})"), "Successfully added to ->log"));
  EXPECT_FALSE(db.isListCached("log"));
  std::string count = cli("QUARKDB>db.log.count()");
  EXPECT_TRUE(has(count, "Total Count -> 5")) << count;
  EXPECT_FALSE(has(count, "[cached]")) << count;
  EXPECT_TRUE(has(cli("QUARKDB>db.log.delete({\"n\" : {\"$gt\" : 2}})"), "Results Deleted Count [3]"));
  count = cli("QUARKDB>db.log.count()");
  EXPECT_TRUE(has(count, "Total Count -> 2")) << count;
  EXPECT_TRUE(has(count, "[cached]")) << count;
}

TEST_F(CommandLineTest, EnableCacheWhenLimitsReachedReportsIt) {
  seedPeople();
  cli("QUARKDB>db.setMaxCachedList(0)");
  std::string out = cli("QUARKDB>db.enableCache(\"people\")");
  EXPECT_TRUE(has(out, "Successfully enabled cache ->people [not in memory yet, cache limits reached]")) << out;
  EXPECT_FALSE(db.isListCached("people"));
}

TEST_F(CommandLineTest, ListsNamedLikeCacheCommandsWork) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"enableCache\")"), "Successfully created ->enableCache"));
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache.add({\"a\":1})"), "Successfully added to ->enableCache"));
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache(\"enableCache\")"), "Successfully enabled cache ->enableCache"));
  EXPECT_TRUE(has(cli("QUARKDB>db.enableCache.count()"), "Total Count -> 1"));
  EXPECT_TRUE(has(cli("QUARKDB>db.disableCache(\"enableCache\")"), "Successfully disabled cache ->enableCache"));
}

TEST_F(CommandLineTest, ShowListsHidesCacheMarkers) {
  cli("QUARKDB>db.create(\"alpha\")");
  cli("QUARKDB>db.enableCache(\"alpha\")");
  ASSERT_TRUE(SPIFFS.exists(cachePath("alpha").c_str()));
  std::string out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "Lists found are..\nalpha")) << out;
  EXPECT_FALSE(has(out, "alpha\nalpha")) << out;
}

TEST_F(CommandLineTest, CacheEnabledFromCliSurvivesReset) {
  seedPeople();
  cli("QUARKDB>db.enableCache(\"people\")");
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  std::string out = cli("QUARKDB>show cache");
  EXPECT_FALSE(has(out, "people")) << out;  // nothing is loaded until the list is used
  out = cli("QUARKDB>db.people.count()");
  EXPECT_TRUE(has(out, "Total Count -> 5")) << out;
  EXPECT_TRUE(has(out, "[cached]")) << out;
  out = cli("QUARKDB>show cache");
  EXPECT_TRUE(has(out, "people : cached [5 records")) << out;
}
