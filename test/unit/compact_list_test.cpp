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

// Tests for compact lists: records stored as length-framed MessagePack
// behind a header (createList(name, true)), and the CLI db.create(name, true).
#include "test_helpers.h"

#include <utils/format_utils.h>

class CompactListTest : public QuarkDBTest {
 protected:
  // Same five people as seedPeople(), in a compact list.
  void seedCompactPeople(const String& list = "people") {
    ASSERT_TRUE(db.createList(list, true));
    ASSERT_TRUE(add(list, R"({"name":"alice","age":30,"temp":23.4,"active":true,"address":{"city":"BLR","pin":560001},"tags":["a","b"],"scores":[10,20,30]})"));
    ASSERT_TRUE(add(list, R"({"name":"bob","age":43,"temp":24.8,"active":false,"address":{"city":"DEL","pin":110001},"tags":["b"],"scores":[5]})"));
    ASSERT_TRUE(add(list, R"({"name":"carol","age":46,"temp":25.8,"active":true,"address":{"city":"BLR","pin":560002},"tags":[],"scores":[50,60]})"));
    ASSERT_TRUE(add(list, R"({"name":"dave","age":24,"temp":26.1,"active":false,"address":{"city":"MUM","pin":400001},"tags":["c"],"scores":[1,2]})"));
    ASSERT_TRUE(add(list, R"({"name":"erin","age":36,"temp":25.9,"active":true,"address":{"city":"DEL","pin":110002},"tags":["a"],"scores":[99]})"));
  }
  const Names everyone{"alice", "bob", "carol", "dave", "erin"};
};

// ------------------------------------------------------------- format ----

TEST_F(CompactListTest, CreateWritesHeaderOnly) {
  EXPECT_TRUE(db.createList("sensors", true));
  EXPECT_EQ(SPIFFS.readRaw(listPath("sensors")), compactHeader());
  EXPECT_EQ(db.getRecordCount("sensors"), 0);
  JsonDocument result;
  EXPECT_EQ(db.getRecords("sensors", "{}", &result), 0);
  EXPECT_TRUE(result.is<JsonArray>());
}

TEST_F(CompactListTest, DefaultCreateIsStillJson) {
  EXPECT_TRUE(db.createList("sensors"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("sensors")), "");
  EXPECT_TRUE(db.createList("other", false));
  EXPECT_EQ(SPIFFS.readRaw(listPath("other")), "");
}

TEST_F(CompactListTest, AddRecordAppendsMsgPackFrame) {
  ASSERT_TRUE(db.createList("kv", true));
  ASSERT_TRUE(add("kv", R"({"a":1})"));
  // {"a":1} in MessagePack: fixmap(1) fixstr "a" positive fixint 1
  const std::string payload("\x81\xA1" "a" "\x01", 4);
  EXPECT_EQ(SPIFFS.readRaw(listPath("kv")), compactHeader() + frame(payload));
  ASSERT_TRUE(add("kv", R"({"b":"xy"})"));
  const std::string payload2("\x81\xA1" "b" "\xA2" "xy", 6);
  EXPECT_EQ(SPIFFS.readRaw(listPath("kv")), compactHeader() + frame(payload) + frame(payload2));
  EXPECT_EQ(db.getRecordCount("kv"), 2);
}

TEST_F(CompactListTest, CompactIsSmallerThanJson) {
  seedPeople("json");
  seedCompactPeople("compact");
  EXPECT_LT(SPIFFS.readRaw(listPath("compact")).size(), SPIFFS.readRaw(listPath("json")).size());
}

TEST_F(CompactListTest, CreateRejectsDuplicateWhateverTheFormat) {
  ASSERT_TRUE(db.createList("sensors", true));
  EXPECT_FALSE(db.createList("sensors", true));
  EXPECT_FALSE(db.createList("sensors", false));
  EXPECT_EQ(SPIFFS.readRaw(listPath("sensors")), compactHeader());
}

TEST_F(CompactListTest, CreateRejectsInvalidNames) {
  EXPECT_FALSE(db.createList("bad name", true));
  EXPECT_FALSE(db.createList("abcdefghijklm", true));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(CompactListTest, CreateFailsWhenFileCannotBeOpened) {
  SPIFFS.failOpen("w");
  EXPECT_FALSE(db.createList("sensors", true));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(CompactListTest, CreateFailsWhenHeaderCannotBeWritten) {
  SPIFFS.failWriteAfter(2);
  EXPECT_FALSE(db.createList("sensors", true));
  EXPECT_FALSE(SPIFFS.exists(listPath("sensors").c_str()));  // no half-written list left behind
}

// --------------------------------------------------------------- crud ----

TEST_F(CompactListTest, RoundTripsAllJsonTypes) {
  ASSERT_TRUE(db.createList("nested", true));
  ASSERT_TRUE(add("nested", R"({"a":{"b":{"c":[1,{"d":"e"}]}},"f":null,"g":-1.5,"h":true,"i":70000,"j":-200,"k":""})"));
  JsonDocument result;
  ASSERT_EQ(db.getRecords("nested", "{}", &result), 1);
  JsonObject rec = result[0];
  EXPECT_EQ(rec["a"]["b"]["c"][1]["d"], "e");
  EXPECT_EQ(rec["a"]["b"]["c"][0], 1);
  EXPECT_TRUE(rec["f"].isNull());
  EXPECT_DOUBLE_EQ(rec["g"].as<double>(), -1.5);
  EXPECT_EQ(rec["h"], true);
  EXPECT_EQ(rec["i"], 70000);
  EXPECT_EQ(rec["j"], -200);
  EXPECT_EQ(rec["k"], "");
}

TEST_F(CompactListTest, FindBehavesLikeJsonList) {
  seedCompactPeople();
  int count = 0;
  EXPECT_EQ(findNames("people", "{}", &count), everyone);
  EXPECT_EQ(count, 5);
  EXPECT_EQ(findNames("people", R"({"age":43})"), (Names{"bob"}));
  EXPECT_EQ(findNames("people", R"({"temp":23.4})"), (Names{"alice"}));
  EXPECT_EQ(findNames("people", R"({"active":false})"), (Names{"bob", "dave"}));
  EXPECT_EQ(findNames("people", R"({"address.city":"BLR"})"), (Names{"alice", "carol"}));
  EXPECT_EQ(findNames("people", R"({"tags.0":"a"})"), (Names{"alice", "erin"}));
  EXPECT_EQ(findNames("people", R"({"age":{"$gt":25,"$lt":40}})"), (Names{"alice", "erin"}));
  EXPECT_EQ(findNames("people", R"({"scores":{"$eleMatch":{"$gt":55}}})"), (Names{"carol", "erin"}));
  EXPECT_TRUE(findNames("people", R"({"name":"zed"})").empty());
  EXPECT_TRUE(findNames("people", R"({"age":"30"})").empty());
}

TEST_F(CompactListTest, FindLimitRowsCapsResultButReportsTotal) {
  seedCompactPeople();
  JsonDocument result;
  EXPECT_EQ(db.getRecords("people", "{}", &result, 2), 5);
  EXPECT_EQ(names(result), (Names{"alice", "bob"}));
}

TEST_F(CompactListTest, FindRejectsBadFilterAndMissingList) {
  seedCompactPeople();
  JsonDocument result;
  EXPECT_EQ(db.getRecords("people", "{bad", &result), -1);
  EXPECT_EQ(db.getRecords("ghost", "{}", &result), -1);
  SPIFFS.failOpen("r");
  EXPECT_EQ(db.getRecords("people", "{}", &result), -1);
  EXPECT_EQ(db.getRecordCount("people"), -1);
}

TEST_F(CompactListTest, UpdateReplacesMatchingRecordsAndKeepsFormat) {
  seedCompactPeople();
  EXPECT_EQ(update("people", R"({"address.city":"DEL"})", R"({"name":"moved","age":1})"), 2);
  EXPECT_EQ(findNames("people", "{}"), (Names{"alice", "moved", "carol", "dave", "moved"}));
  EXPECT_EQ(db.getRecordCount("people"), 5);
  JsonDocument result;
  ASSERT_EQ(db.getRecords("people", R"({"name":"moved"})", &result), 2);
  EXPECT_EQ(result[0]["age"], 1);
  EXPECT_TRUE(result[0]["temp"].isNull());  // full replace, as for JSON lists
  std::string raw = SPIFFS.readRaw(listPath("people"));
  EXPECT_EQ(raw.substr(0, compactHeader().size()), compactHeader());
  EXPECT_EQ(raw.find('{'), std::string::npos);  // still MessagePack, not JSON
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

TEST_F(CompactListTest, UpdateNoMatchLeavesFileUntouched) {
  seedCompactPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  EXPECT_EQ(update("people", R"({"age":99})", R"({"name":"x"})"), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
}

TEST_F(CompactListTest, UpdateFailsWhenRewriteOpenFails) {
  seedCompactPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  SPIFFS.failOpen("w");
  EXPECT_EQ(update("people", "{}", R"({"x":1})"), -1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
}

TEST_F(CompactListTest, DeleteRecordsRemovesMatches) {
  seedCompactPeople();
  EXPECT_EQ(db.deleteRecords("people", R"({"active":true})"), 3);
  EXPECT_EQ(findNames("people", "{}"), (Names{"bob", "dave"}));
  EXPECT_EQ(db.getRecordCount("people"), 2);
  EXPECT_EQ(db.deleteRecords("people", "{}"), 2);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), compactHeader());  // empty but still compact
  ASSERT_TRUE(add("people", R"({"name":"new"})"));
  EXPECT_EQ(findNames("people", "{}"), (Names{"new"}));
}

TEST_F(CompactListTest, DeleteRecordsFailsWhenRewriteOpenFails) {
  seedCompactPeople();
  SPIFFS.failOpen("w");
  EXPECT_EQ(db.deleteRecords("people", "{}"), -1);
  EXPECT_EQ(db.getRecordCount("people"), 5);
}

TEST_F(CompactListTest, DeleteListRemovesFile) {
  seedCompactPeople();
  EXPECT_TRUE(db.deleteList("people"));
  EXPECT_TRUE(SPIFFS.paths().empty());
  EXPECT_EQ(db.getRecordCount("people"), -1);
}

TEST_F(CompactListTest, AddFailsForMissingListOrAppendFailure) {
  EXPECT_FALSE(add("ghost", R"({"x":1})"));
  ASSERT_TRUE(db.createList("people", true));
  SPIFFS.failOpen("a");
  EXPECT_FALSE(add("people", R"({"x":1})"));
  EXPECT_EQ(db.getRecordCount("people"), 0);
}

TEST_F(CompactListTest, AddFailsWhenFlashFillsUpMidRecord) {
  ASSERT_TRUE(db.createList("people", true));
  ASSERT_TRUE(add("people", R"({"name":"first"})"));
  std::string intact = SPIFFS.readRaw(listPath("people"));
  SPIFFS.failWriteAfter(5);
  EXPECT_FALSE(add("people", R"({"name":"lost"})"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")).size(), intact.size() + 5);  // torn frame left behind
  EXPECT_EQ(findNames("people", "{}"), (Names{"first"}));
  SPIFFS.unlimitedWrites();
  // the next append repairs the torn frame first
  ASSERT_TRUE(add("people", R"({"name":"third"})"));
  EXPECT_EQ(findNames("people", "{}"), (Names{"first", "third"}));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), intact + frame(std::string("\x81\xA4name\xA5" "third", 12)));
}

TEST_F(CompactListTest, ThreeHundredRecords) {
  ASSERT_TRUE(db.createList("big", true));
  for (int i = 0; i < 300; i++) {
    JsonDocument doc;
    doc["v"] = i;
    ASSERT_TRUE(db.addRecord("big", doc.as<JsonObject>()));
  }
  EXPECT_EQ(db.getRecordCount("big"), 300);
  JsonDocument all;
  EXPECT_EQ(db.getRecords("big", "{}", &all, 300), 300);
  EXPECT_EQ(all.size(), 300u);
  EXPECT_EQ(all[299]["v"], 299);
  EXPECT_EQ(db.getRecords("big", R"({"v":{"$gte":290}})", &all), 10);
}

TEST_F(CompactListTest, JsonAndCompactListsCoexist) {
  seedPeople("json");
  seedCompactPeople("compact");
  EXPECT_EQ(findNames("json", R"({"age":{"$gte":43}})"), (Names{"bob", "carol"}));
  EXPECT_EQ(findNames("compact", R"({"age":{"$gte":43}})"), (Names{"bob", "carol"}));
  EXPECT_EQ(db.deleteRecords("compact", "{}"), 5);
  EXPECT_EQ(db.getRecordCount("json"), 5);
  EXPECT_EQ(update("json", "{}", R"({"x":1})"), 5);
  EXPECT_EQ(SPIFFS.readRaw(listPath("compact")), compactHeader());
}

TEST_F(CompactListTest, ExistingJsonFilesWithoutHeaderStillWork) {
  // A list written by an older version: plain JSON lines, no header
  SPIFFS.writeRaw(listPath("legacy"), "{\"name\":\"ok1\"}\r\n{\"name\":\"ok2\"}\r\n");
  EXPECT_EQ(findNames("legacy", "{}"), (Names{"ok1", "ok2"}));
  ASSERT_TRUE(add("legacy", R"({"name":"ok3"})"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("legacy")),
            "{\"name\":\"ok1\"}\r\n{\"name\":\"ok2\"}\r\n{\"name\":\"ok3\"}\r\n");
}

TEST_F(CompactListTest, ShortJsonFileIsNotMistakenForCompact) {
  SPIFFS.writeRaw(listPath("tiny"), "{}\r\n");
  EXPECT_EQ(db.getRecordCount("tiny"), 1);
  SPIFFS.writeRaw(listPath("tiny2"), "{\"a\":1}");
  EXPECT_EQ(db.getRecordCount("tiny2"), 1);
}

// ---------------------------------------------------- damaged frames ----

TEST_F(CompactListTest, CorruptPayloadInsideAFrameIsSkipped) {
  const std::string first = frame(std::string("\x81\xA4name\xA5" "first", 12));
  const std::string second = frame(std::string("\x81\xA4name\xA6second", 13));
  // 0xC1 is never valid MessagePack; the frame itself is well formed so the
  // records behind it stay readable, like a corrupt line in a JSON list
  const std::string garbage = frame(std::string("\xC1\xC1\xC1", 3));
  SPIFFS.writeRaw(listPath("kv"), compactHeader() + first + garbage + second);
  EXPECT_EQ(findNames("kv", "{}"), (Names{"first", "second"}));
  EXPECT_EQ(db.getRecordCount("kv"), 2);
  ASSERT_TRUE(add("kv", R"({"name":"third"})"));
  EXPECT_EQ(findNames("kv", "{}"), (Names{"first", "second", "third"}));
  // a rewrite drops the corrupt frame
  EXPECT_EQ(db.deleteRecords("kv", R"({"name":"third"})"), 1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("kv")), compactHeader() + first + second);
}

TEST_F(CompactListTest, CorruptLastFrameIsDroppedBeforeNextAppend) {
  ASSERT_TRUE(db.createList("kv", true));
  ASSERT_TRUE(add("kv", R"({"name":"first"})"));
  std::string intact = SPIFFS.readRaw(listPath("kv"));
  SPIFFS.writeRaw(listPath("kv"), intact + frame(std::string("\xC1\xC1\xC1", 3)));
  EXPECT_EQ(db.getRecordCount("kv"), 1);
  ASSERT_TRUE(add("kv", R"({"name":"second"})"));
  EXPECT_EQ(findNames("kv", "{}"), (Names{"first", "second"}));
  EXPECT_EQ(SPIFFS.readRaw(listPath("kv")), intact + frame(std::string("\x81\xA4name\xA6second", 13)));
}

TEST_F(CompactListTest, TornFrameAtEndIsIgnoredByReads) {
  ASSERT_TRUE(db.createList("kv", true));
  ASSERT_TRUE(add("kv", R"({"name":"first"})"));
  std::string intact = SPIFFS.readRaw(listPath("kv"));
  // power loss halfway through the next append: length prefix + part of the payload
  SPIFFS.writeRaw(listPath("kv"), intact + std::string("\x0D\x00\x81\xA4na", 6));
  EXPECT_EQ(findNames("kv", "{}"), (Names{"first"}));
  EXPECT_EQ(db.getRecordCount("kv"), 1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("kv")).size(), intact.size() + 6);  // reads never modify
}

TEST_F(CompactListTest, TornFrameIsRepairedBeforeNextAppend) {
  ASSERT_TRUE(db.createList("kv", true));
  ASSERT_TRUE(add("kv", R"({"name":"first"})"));
  std::string intact = SPIFFS.readRaw(listPath("kv"));
  SPIFFS.writeRaw(listPath("kv"), intact + std::string("\x0D\x00\x81\xA4na", 6));
  ASSERT_TRUE(add("kv", R"({"name":"second"})"));
  EXPECT_EQ(findNames("kv", "{}"), (Names{"first", "second"}));
  EXPECT_EQ(SPIFFS.readRaw(listPath("kv")), intact + frame(std::string("\x81\xA4name\xA6second", 13)));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("kv").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("kv").c_str()));
}

TEST_F(CompactListTest, TornFrameOfOnlyAFewBytesIsRepaired) {
  ASSERT_TRUE(db.createList("kv", true));
  ASSERT_TRUE(add("kv", R"({"name":"first"})"));
  std::string intact = SPIFFS.readRaw(listPath("kv"));
  for (const std::string& tail : {std::string("\x0D", 1), std::string("\x0D\x00", 2), std::string("\x0D\x00\x81", 3)}) {
    SPIFFS.writeRaw(listPath("kv"), intact + tail);
    ASSERT_TRUE(add("kv", R"({"name":"second"})")) << tail.size();
    EXPECT_EQ(findNames("kv", "{}"), (Names{"first", "second"})) << tail.size();
    EXPECT_EQ(db.deleteRecords("kv", R"({"name":"second"})"), 1);
    EXPECT_EQ(SPIFFS.readRaw(listPath("kv")), intact);
  }
}

TEST_F(CompactListTest, TornTrailerIsRepaired) {
  ASSERT_TRUE(db.createList("kv", true));
  ASSERT_TRUE(add("kv", R"({"name":"first"})"));
  std::string intact = SPIFFS.readRaw(listPath("kv"));
  // everything but the last byte of the trailing length
  SPIFFS.writeRaw(listPath("kv"), intact.substr(0, intact.size() - 1));
  EXPECT_EQ(db.getRecordCount("kv"), 0);
  ASSERT_TRUE(add("kv", R"({"name":"second"})"));
  EXPECT_EQ(findNames("kv", "{}"), (Names{"second"}));
}

TEST_F(CompactListTest, TornFrameRepairFailureDoesNotAppend) {
  ASSERT_TRUE(db.createList("kv", true));
  ASSERT_TRUE(add("kv", R"({"name":"first"})"));
  std::string damaged = SPIFFS.readRaw(listPath("kv")) + std::string("\x0D\x00\x81", 3);
  SPIFFS.writeRaw(listPath("kv"), damaged);
  SPIFFS.failOpen("w");  // the repair rewrite cannot create its temp file
  EXPECT_FALSE(add("kv", R"({"name":"second"})"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("kv")), damaged);  // nothing appended behind the torn frame
}

TEST_F(CompactListTest, PowerLossDuringAppendLosesOnlyThatRecord) {
  ASSERT_TRUE(db.createList("log", true));
  ASSERT_TRUE(add("log", R"({"name":"first"})"));
  SPIFFS.powerLossAfterOpen("a");
  EXPECT_FALSE(add("log", R"({"name":"lost"})"));
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  ASSERT_TRUE(add("log", R"({"name":"third"})"));
  EXPECT_EQ(findNames("log", "{}"), (Names{"first", "third"}));
}

TEST_F(CompactListTest, PowerLossWhileRemovingListInstallsCompleteNewFile) {
  seedCompactPeople();
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  update("people", R"({"name":"alice"})", R"({"name":"ann"})");
  ASSERT_TRUE(SPIFFS.exists(listPath("people").c_str()));  // half-erased
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann", "bob", "carol", "dave", "erin"}));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")).substr(0, compactHeader().size()), compactHeader());
}

TEST_F(CompactListTest, PowerLossWhileWritingTempFileKeepsOriginal) {
  seedCompactPeople();
  std::string original = SPIFFS.readRaw(listPath("people"));
  SPIFFS.powerLossAfterOpen("w");
  db.deleteRecords("people", R"({"name":"alice"})");
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), original);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
}

TEST_F(CompactListTest, CompactNewFileIsInstalledWhenListFileIsGone) {
  SPIFFS.writeRaw(newPath("people"), compactHeader() + frame(std::string("\x81\xA4name\xA3" "ann", 10)));
  EXPECT_EQ(db.getRecordCount("people"), 1);
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann"}));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

// ---------------------------------------------------------------- cli ----

class CompactCommandLineTest : public CompactListTest {
 protected:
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

TEST_F(CompactCommandLineTest, CreateWithCompactFlag) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\", true)"), "Successfully created ->people [compact]"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), compactHeader());
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"other\" , false)"), "Successfully created ->other"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("other")), "");
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"third\",TRUE)"), "Successfully created ->third [compact]"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\", true)"), "Failed to create ->people"));
}

TEST_F(CompactCommandLineTest, CreateFlagValidation) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\", yes)"), "Use true or false"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\", \"true\")"), "Use true or false"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\", true, true)"), "Enclose list name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\",)"), "Enclose list name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"people\" true)"), "Enclose list name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"\", true)"), "Empty List Name"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"bad name\", true)"), "alphanumeric"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(CompactCommandLineTest, ListOperationsWorkOnCompactList) {
  cli("QUARKDB>db.create(\"people\", true)");
  EXPECT_TRUE(has(cli("QUARKDB>db.people.add({\"name\":\"alice\",\"age\":30})"), "Successfully added to ->people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.add({\"name\":\"bob\",\"age\":43})"), "Successfully added to ->people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.count()"), "Total Count -> 2"));
  std::string found = cli("QUARKDB>db.people.find({\"age\" : {\"$gt\" : 35}})");
  EXPECT_TRUE(has(found, "\"bob\"")) << found;
  EXPECT_FALSE(has(found, "\"alice\"")) << found;
  EXPECT_TRUE(has(cli("QUARKDB>db.people.update({ \"filter\" : {\"age\" : 30} , \"updateObj\" : {\"age\" : 31 , \"name\" : \"ann\"} })"),
                  "Results Updated Count [1]"));
  EXPECT_TRUE(has(cli("QUARKDB>db.people.delete({\"age\":43})"), "Results Deleted Count [1]"));
  EXPECT_EQ(findNames("people", "{}"), (Names{"ann"}));
  EXPECT_TRUE(has(cli("QUARKDB>db.delete(\"people\")"), "Successfully deleted ->people"));
  EXPECT_TRUE(SPIFFS.paths().empty());
}

TEST_F(CompactCommandLineTest, ShowListsMarksCompactLists) {
  cli("QUARKDB>db.create(\"alpha\")");
  cli("QUARKDB>db.create(\"beta\", true)");
  std::string out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "Lists found are..\nalpha\nbeta [compact]")) << out;
}

TEST_F(CompactCommandLineTest, ShowListsMarksInterruptedCompactList) {
  SPIFFS.writeRaw(newPath("people"), compactHeader());
  std::string out = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(out, "Lists found are..\npeople [compact]")) << out;
}
