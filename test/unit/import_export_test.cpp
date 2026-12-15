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

// Tests for importList/exportList (one list to/from a JSON lines or compact
// file) and exportAll/importAll (every list to/from one QuarkDB archive),
// through the API and the CLI.
#include "test_helpers.h"

#include <utils/format_utils.h>

class ImportExportTest : public QuarkDBTest {
 protected:
  void seedCompactPeople(const String& list = "people") {
    ASSERT_TRUE(db.createList(list, true));
    ASSERT_TRUE(add(list, R"({"name":"alice","age":30,"active":true,"address":{"city":"BLR"},"tags":["a","b"]})"));
    ASSERT_TRUE(add(list, R"({"name":"bob","age":43,"active":false,"address":{"city":"DEL"},"tags":["b"]})"));
    ASSERT_TRUE(add(list, R"({"name":"carol","age":46,"active":true,"address":{"city":"BLR"},"tags":[]})"));
    ASSERT_TRUE(add(list, R"({"name":"dave","age":24,"active":false,"address":{"city":"MUM"},"tags":["c"]})"));
    ASSERT_TRUE(add(list, R"({"name":"erin","age":36,"active":true,"address":{"city":"DEL"},"tags":["a"]})"));
  }
  static std::string archiveHeader() { return std::string("\xC1QDBA\x01", 6); }
  static std::string u16(uint32_t v) { return std::string{char(v & 0xFF), char((v >> 8) & 0xFF)}; }
  static std::string u32(uint32_t v) {
    return std::string{char(v & 0xFF), char((v >> 8) & 0xFF), char((v >> 16) & 0xFF), char((v >> 24) & 0xFF)};
  }
  // One 26 byte table of contents entry
  static std::string entry(const std::string& name, bool compact, uint32_t start, uint32_t end, uint32_t records,
                           int nameLenOverride = -1) {
    std::string e(1, char(nameLenOverride < 0 ? name.size() : nameLenOverride));
    e += name + std::string(12 - name.size(), '\0');
    e += char(compact ? 1 : 0);
    return e + u32(start) + u32(end) + u32(records);
  }
  // A complete archive: header, table, sections and a correct trailer
  struct ArchiveList {
    std::string name;
    bool compact;
    std::vector<std::string> payloads;  // MessagePack records
  };
  static std::string buildArchive(const std::vector<ArchiveList>& lists, int recordCountDelta = 0,
                                  std::vector<std::string> tocOverride = {}) {
    std::string toc, sections;
    uint32_t offset = 6 + 2 + 26 * lists.size(), total = 0;
    for (size_t i = 0; i < lists.size(); i++) {
      std::string section;
      for (auto& p : lists[i].payloads) section += frame(p);
      if (i < tocOverride.size() && !tocOverride[i].empty())
        toc += tocOverride[i];
      else
        toc += entry(lists[i].name, lists[i].compact, offset, offset + section.size(), lists[i].payloads.size());
      offset += section.size();
      total += lists[i].payloads.size();
      sections += section;
    }
    std::string body = u16(lists.size()) + toc + sections + "E" + u32(total + recordCountDelta);
    uint32_t hash = DBFormatUtils::hash(QUARKDB_FNV_OFFSET, reinterpret_cast<const uint8_t*>(body.data()), body.size());
    return archiveHeader() + body + u32(hash);
  }
  static const std::string& payloadX() { static const std::string p("\x81\xA1" "x" "\x01", 4); return p; }
  static bool isCompactFile(const std::string& path) {
    return SPIFFS.readRaw(path).compare(0, 6, compactHeader()) == 0;
  }
  // Lists currently in the DB, via the CLI's "show lists"
  std::string showLists() {
    Serial.reset();
    Serial.feed("QUARKDB>show lists\n");
    db.processSerialCommand();
    return Serial.output();
  }
  const Names everyone{"alice", "bob", "carol", "dave", "erin"};
};

// --------------------------------------------------------- exportList ----

TEST_F(ImportExportTest, ExportJsonListAsJsonLines) {
  seedPeople();
  EXPECT_TRUE(db.exportList("people", "/people.jsonl", false));
  EXPECT_EQ(SPIFFS.readRaw("/people.jsonl"), SPIFFS.readRaw(listPath("people")));
  EXPECT_FALSE(SPIFFS.exists("/__quarkdb__/people.jsonl.tmp"));
}

TEST_F(ImportExportTest, ExportPathGetsLeadingSlash) {
  seedPeople();
  EXPECT_TRUE(db.exportList("people", "people.jsonl", false));
  EXPECT_TRUE(SPIFFS.exists("/people.jsonl"));
  EXPECT_TRUE(db.exportList("people", "  backup.jsonl  ", false));
  EXPECT_TRUE(SPIFFS.exists("/backup.jsonl"));
}

TEST_F(ImportExportTest, ExportJsonListAsCompact) {
  seedPeople();
  EXPECT_TRUE(db.exportList("people", "/people.bin", true));
  std::string out = SPIFFS.readRaw("/people.bin");
  EXPECT_TRUE(isCompactFile("/people.bin"));
  EXPECT_LT(out.size(), SPIFFS.readRaw(listPath("people")).size());
  // the export is exactly what a compact list with the same records holds
  ASSERT_TRUE(db.createList("copy", true));
  JsonDocument all;
  ASSERT_EQ(db.getRecords("people", "{}", &all), 5);
  for (JsonVariant v : all.as<JsonArray>()) ASSERT_TRUE(db.addRecord("copy", v.as<JsonObject>()));
  EXPECT_EQ(out, SPIFFS.readRaw(listPath("copy")));
}

TEST_F(ImportExportTest, ExportCompactListAsJsonLines) {
  seedCompactPeople();
  EXPECT_TRUE(db.exportList("people", "/people.jsonl", false));
  std::string out = SPIFFS.readRaw("/people.jsonl");
  EXPECT_EQ(out.substr(0, 1), "{");
  EXPECT_NE(out.find("{\"name\":\"alice\",\"age\":30,\"active\":true,\"address\":{\"city\":\"BLR\"},\"tags\":[\"a\",\"b\"]}\r\n"), std::string::npos) << out;
  EXPECT_EQ(std::count(out.begin(), out.end(), '\n'), 5);
}

TEST_F(ImportExportTest, ExportCompactListAsCompact) {
  seedCompactPeople();
  EXPECT_TRUE(db.exportList("people", "/people.bin", true));
  EXPECT_EQ(SPIFFS.readRaw("/people.bin"), SPIFFS.readRaw(listPath("people")));
}

TEST_F(ImportExportTest, ExportEmptyList) {
  ASSERT_TRUE(db.createList("empty"));
  EXPECT_TRUE(db.exportList("empty", "/e.jsonl", false));
  EXPECT_EQ(SPIFFS.readRaw("/e.jsonl"), "");
  EXPECT_TRUE(db.exportList("empty", "/e.bin", true));
  EXPECT_EQ(SPIFFS.readRaw("/e.bin"), compactHeader());
}

TEST_F(ImportExportTest, ExportSkipsCorruptAndTornRecords) {
  SPIFFS.writeRaw(listPath("raw"), "{\"name\":\"ok1\"}\n{broken\n\n{\"name\":\"ok2\"}\r\n{\"name\":\"to");
  EXPECT_TRUE(db.exportList("raw", "/raw.jsonl", false));
  EXPECT_EQ(SPIFFS.readRaw("/raw.jsonl"), "{\"name\":\"ok1\"}\r\n{\"name\":\"ok2\"}\r\n");
}

TEST_F(ImportExportTest, ExportOverwritesExistingFile) {
  seedPeople();
  SPIFFS.writeRaw("/people.jsonl", "old stuff that is longer than the export\n");
  ASSERT_EQ(db.deleteRecords("people", R"({"age":{"$gt":0}})"), 5);
  EXPECT_TRUE(db.exportList("people", "/people.jsonl", false));
  EXPECT_EQ(SPIFFS.readRaw("/people.jsonl"), "");
}

TEST_F(ImportExportTest, ExportRejectsBadArguments) {
  seedPeople();
  EXPECT_FALSE(db.exportList("ghost", "/x.jsonl", false));
  EXPECT_FALSE(db.exportList("bad name", "/x.jsonl", false));
  EXPECT_FALSE(db.exportList("people", "", false));
  EXPECT_FALSE(db.exportList("people", "   ", false));
  EXPECT_FALSE(db.exportList("people", "/dir/", false));
  EXPECT_FALSE(db.exportList("people", "/this-path-is-far-too-long-for-spiffs.jsonl", false));
  // never write into the folder that holds the lists
  EXPECT_FALSE(db.exportList("people", "/__quarkdb__/other.jsonl", false));
  EXPECT_FALSE(db.exportList("people", "__quarkdb__/other.jsonl", true));
  EXPECT_FALSE(SPIFFS.exists("/x.jsonl"));
  EXPECT_FALSE(SPIFFS.exists(listPath("other").c_str()));
  EXPECT_EQ(db.getRecordCount("people"), 5);
}

TEST_F(ImportExportTest, ExportFailsWhenFileCannotBeCreated) {
  seedPeople();
  SPIFFS.failOpen("w");
  EXPECT_FALSE(db.exportList("people", "/people.jsonl", false));
  EXPECT_FALSE(SPIFFS.exists("/people.jsonl"));
}

TEST_F(ImportExportTest, ExportRemovesPartialFileWhenFlashFillsUp) {
  seedPeople();
  SPIFFS.failWriteAfter(40);
  EXPECT_FALSE(db.exportList("people", "/people.jsonl", false));
  EXPECT_FALSE(SPIFFS.exists("/people.jsonl"));
  SPIFFS.failWriteAfter(10);
  EXPECT_FALSE(db.exportList("people", "/people.bin", true));
  EXPECT_FALSE(SPIFFS.exists("/people.bin"));
  SPIFFS.failWriteAfter(3);  // not even the header
  EXPECT_FALSE(db.exportList("people", "/people.bin", true));
  EXPECT_FALSE(SPIFFS.exists("/people.bin"));
  EXPECT_EQ(db.getRecordCount("people"), 5);
}

// --------------------------------------------------------- importList ----

TEST_F(ImportExportTest, ImportJsonLinesCreatesJsonList) {
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\",\"n\":1}\n\n  {\"name\":\"y\",\"n\":2}  \r\n{\"name\":\"z\",\"n\":3}");
  EXPECT_TRUE(db.importList("people", "/in.jsonl", false));
  EXPECT_EQ(findNames("people", "{}"), (Names{"x", "y", "z"}));
  EXPECT_EQ(db.getRecordCount("people"), 3);
  // stored as canonical JSON lines, one per record
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")),
            "{\"name\":\"x\",\"n\":1}\r\n{\"name\":\"y\",\"n\":2}\r\n{\"name\":\"z\",\"n\":3}\r\n");
  EXPECT_TRUE(SPIFFS.exists("/in.jsonl"));  // the source file is left alone
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

TEST_F(ImportExportTest, ImportCompactFileCreatesCompactList) {
  seedCompactPeople("src");
  ASSERT_TRUE(db.exportList("src", "/people.bin", true));
  EXPECT_TRUE(db.importList("people", "people.bin", true));
  EXPECT_TRUE(isCompactFile(listPath("people")));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), SPIFFS.readRaw(listPath("src")));
  EXPECT_EQ(findNames("people", R"({"address.city":"BLR"})"), (Names{"alice", "carol"}));
  EXPECT_EQ(update("people", R"({"name":"bob"})", R"({"name":"robert"})"), 1);
  EXPECT_TRUE(isCompactFile(listPath("people")));
}

TEST_F(ImportExportTest, ImportReplacesExistingListWhateverItsFormat) {
  seedCompactPeople();
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"only\"}\n");
  EXPECT_TRUE(db.importList("people", "/in.jsonl", false));
  EXPECT_EQ(findNames("people", "{}"), (Names{"only"}));
  EXPECT_FALSE(isCompactFile(listPath("people")));  // now a JSON list, like the file
  ASSERT_TRUE(db.exportList("people", "/in.bin", true));
  EXPECT_TRUE(db.importList("people", "/in.bin", true));
  EXPECT_TRUE(isCompactFile(listPath("people")));
  EXPECT_EQ(findNames("people", "{}"), (Names{"only"}));
}

TEST_F(ImportExportTest, ImportOfEmptyFileGivesEmptyList) {
  seedPeople();
  SPIFFS.writeRaw("/empty.jsonl", "");
  EXPECT_TRUE(db.importList("people", "/empty.jsonl", false));
  EXPECT_EQ(db.getRecordCount("people"), 0);
  SPIFFS.writeRaw("/empty.bin", compactHeader());
  EXPECT_TRUE(db.importList("people", "/empty.bin", true));
  EXPECT_EQ(db.getRecordCount("people"), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), compactHeader());
}

TEST_F(ImportExportTest, ImportRoundTripPreservesRecords) {
  seedPeople();
  ASSERT_TRUE(db.exportList("people", "/p.jsonl", false));
  ASSERT_TRUE(db.exportList("people", "/p.bin", true));
  ASSERT_TRUE(db.deleteList("people"));
  EXPECT_TRUE(db.importList("fromjson", "/p.jsonl", false));
  EXPECT_TRUE(db.importList("frombin", "/p.bin", true));
  for (const char* list : {"fromjson", "frombin"}) {
    EXPECT_EQ(findNames(list, "{}"), everyone) << list;
    EXPECT_EQ(findNames(list, R"({"temp":{"$gte":25.8}})"), (Names{"carol", "dave", "erin"})) << list;
    EXPECT_EQ(findNames(list, R"({"scores":{"$eleMatch":{"$eq":5}}})"), (Names{"bob"})) << list;
    JsonDocument result;
    ASSERT_EQ(db.getRecords(list, R"({"name":"alice"})", &result), 1) << list;
    EXPECT_EQ(result[0]["address"]["pin"], 560001) << list;
    EXPECT_EQ(result[0]["active"], true) << list;
  }
}

TEST_F(ImportExportTest, ImportRejectsBadArguments) {
  seedPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\"}\n");
  EXPECT_FALSE(db.importList("bad name", "/in.jsonl", false));
  EXPECT_FALSE(db.importList("abcdefghijklm", "/in.jsonl", false));
  EXPECT_FALSE(db.importList("people", "", false));
  EXPECT_FALSE(db.importList("people", "/missing.jsonl", false));
  EXPECT_FALSE(db.importList("people", "/this-path-is-far-too-long-for-spiffs.jsonl", false));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
}

TEST_F(ImportExportTest, ImportRejectsInvalidJsonLineAndKeepsExistingList) {
  seedPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\"}\n{broken\n{\"name\":\"y\"}\n");
  EXPECT_FALSE(db.importList("people", "/in.jsonl", false));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
  EXPECT_NE(Serial.output().find("Invalid record 2"), std::string::npos) << Serial.output();
}

TEST_F(ImportExportTest, ImportRejectsRecordsThatAreNotObjects) {
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\"}\n[1,2]\n");
  EXPECT_FALSE(db.importList("people", "/in.jsonl", false));
  SPIFFS.writeRaw("/in2.jsonl", "42\n");
  EXPECT_FALSE(db.importList("people", "/in2.jsonl", false));
  EXPECT_EQ(db.getRecordCount("people"), -1);
  EXPECT_TRUE(SPIFFS.paths().size() == 2);
}

TEST_F(ImportExportTest, ImportRejectsFormatMismatch) {
  seedPeople();
  ASSERT_TRUE(db.exportList("people", "/p.jsonl", false));
  ASSERT_TRUE(db.exportList("people", "/p.bin", true));
  EXPECT_FALSE(db.importList("a", "/p.jsonl", true));   // JSON file declared compact
  EXPECT_FALSE(db.importList("b", "/p.bin", false));    // compact file declared JSON
  EXPECT_EQ(db.getRecordCount("a"), -1);
  EXPECT_EQ(db.getRecordCount("b"), -1);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("a").c_str()));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("b").c_str()));
}

TEST_F(ImportExportTest, ImportRejectsTruncatedCompactFile) {
  seedCompactPeople();
  std::string full = SPIFFS.readRaw(listPath("people"));
  SPIFFS.writeRaw("/cut.bin", full.substr(0, full.size() - 3));
  EXPECT_FALSE(db.importList("copy", "/cut.bin", true));
  EXPECT_EQ(db.getRecordCount("copy"), -1);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("copy").c_str()));
  SPIFFS.writeRaw("/short.bin", compactHeader().substr(0, 4));
  EXPECT_FALSE(db.importList("copy", "/short.bin", true));
  // a frame whose payload is not MessagePack
  SPIFFS.writeRaw("/bad.bin", compactHeader() + frame(std::string("\xC1\xC1", 2)));
  EXPECT_FALSE(db.importList("copy", "/bad.bin", true));
  // a frame whose payload is not an object
  SPIFFS.writeRaw("/arr.bin", compactHeader() + frame(std::string("\x91\x01", 2)));
  EXPECT_FALSE(db.importList("copy", "/arr.bin", true));
  EXPECT_EQ(db.getRecordCount("copy"), -1);
}

TEST_F(ImportExportTest, ImportFailsWhenTempCannotBeWrittenAndKeepsList) {
  seedPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\"}\n{\"name\":\"y\"}\n");
  SPIFFS.failOpen("w");
  EXPECT_FALSE(db.importList("people", "/in.jsonl", false));
  SPIFFS.failOpen("w", false);
  SPIFFS.failWriteAfter(10);
  EXPECT_FALSE(db.importList("people", "/in.jsonl", false));
  SPIFFS.unlimitedWrites();
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

TEST_F(ImportExportTest, ImportFailsWhenRenameFailsAndKeepsList) {
  seedPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\"}\n");
  SPIFFS.failRename();
  EXPECT_FALSE(db.importList("people", "/in.jsonl", false));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

TEST_F(ImportExportTest, ImportPowerLossWhileWritingTempKeepsList) {
  seedPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\"}\n");
  SPIFFS.powerLossAfterOpen("w");
  EXPECT_FALSE(db.importList("people", "/in.jsonl", false));
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
}

TEST_F(ImportExportTest, ImportPowerLossWhileReplacingListRollsForward) {
  seedPeople();
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\"}\n");
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  EXPECT_FALSE(db.importList("people", "/in.jsonl", false));
  ASSERT_TRUE(SPIFFS.exists(newPath("people").c_str()));
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(findNames("people", "{}"), (Names{"x"}));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

TEST_F(ImportExportTest, ImportCleansUpLeftoversOfAnInterruptedRewrite) {
  seedPeople();
  SPIFFS.writeRaw(tmpPath("people"), "junk");
  SPIFFS.writeRaw(newPath("people"), "{\"name\":\"zed\"}\r\n");
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\"}\n");
  EXPECT_TRUE(db.importList("people", "/in.jsonl", false));
  EXPECT_EQ(findNames("people", "{}"), (Names{"x"}));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

TEST_F(ImportExportTest, ImportFromAnotherListsFileWorks) {
  seedPeople("src");
  EXPECT_TRUE(db.importList("dst", listPath("src").c_str(), false));
  EXPECT_EQ(findNames("dst", "{}"), everyone);
  EXPECT_EQ(findNames("src", "{}"), everyone);
}

// ------------------------------------------------ exportAll/importAll ----

TEST_F(ImportExportTest, ExportAllWritesTableOfContentsSectionsAndChecksum) {
  ASSERT_TRUE(db.createList("a"));
  ASSERT_TRUE(add("a", R"({"x":1})"));
  ASSERT_TRUE(db.createList("b", true));
  ASSERT_TRUE(add("b", R"({"y":2})"));
  ASSERT_TRUE(add("b", R"({"y":3})"));
  EXPECT_TRUE(db.exportAll("/backup.dm"));
  const std::string y2("\x81\xA1" "y" "\x02", 4), y3("\x81\xA1" "y" "\x03", 4);
  // header 6 + count 2 + two 26 byte entries = 60; "a" is one 8 byte frame, "b" two
  std::string expected = archiveHeader() + u16(2);
  expected += entry("a", false, 60, 68, 1);
  expected += entry("b", true, 68, 84, 2);
  expected += frame(payloadX()) + frame(y2) + frame(y3);
  expected += "E" + u32(3);
  uint32_t hash = DBFormatUtils::hash(QUARKDB_FNV_OFFSET, reinterpret_cast<const uint8_t*>(expected.data()) + 6, expected.size() - 6);
  expected += u32(hash);
  EXPECT_EQ(SPIFFS.readRaw("/backup.dm"), expected);
  EXPECT_EQ(SPIFFS.readRaw("/backup.dm"), buildArchive({{"a", false, {payloadX()}}, {"b", true, {y2, y3}}}));
}

TEST_F(ImportExportTest, ExportAllWithNoListsWritesEmptyArchive) {
  EXPECT_TRUE(db.exportAll("backup.dm"));
  EXPECT_EQ(SPIFFS.readRaw("/backup.dm").substr(0, 6), archiveHeader());
  EXPECT_EQ(SPIFFS.readRaw("/backup.dm").size(), 6u + 2 + 9);
  EXPECT_EQ(SPIFFS.readRaw("/backup.dm"), buildArchive({}));
  EXPECT_TRUE(db.importAll("/backup.dm"));
  EXPECT_NE(showLists().find("No Lists Found"), std::string::npos);
}

TEST_F(ImportExportTest, ExportAllRejectsBadPathsAndFailures) {
  seedPeople();
  EXPECT_FALSE(db.exportAll(""));
  EXPECT_FALSE(db.exportAll("/__quarkdb__/backup.dm"));
  EXPECT_FALSE(db.exportAll("/this-path-is-far-too-long-for-spiffs.dm"));
  SPIFFS.failOpen("w");
  EXPECT_FALSE(db.exportAll("/backup.dm"));
  SPIFFS.failOpen("w", false);
  SPIFFS.failWriteAfter(30);
  EXPECT_FALSE(db.exportAll("/backup.dm"));
  EXPECT_FALSE(SPIFFS.exists("/backup.dm"));
  SPIFFS.unlimitedWrites();
  SPIFFS.failOpen("r");
  EXPECT_FALSE(db.exportAll("/backup.dm"));
  EXPECT_FALSE(SPIFFS.exists("/backup.dm"));
}

TEST_F(ImportExportTest, ImportAllRestoresEveryListInItsFormat) {
  seedPeople("json");
  seedCompactPeople("compact");
  ASSERT_TRUE(db.createList("empty", true));
  std::string jsonBefore = SPIFFS.readRaw(listPath("json"));
  std::string compactBefore = SPIFFS.readRaw(listPath("compact"));
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  ASSERT_TRUE(db.removeAllLists());
  EXPECT_NE(showLists().find("No Lists Found"), std::string::npos);
  ASSERT_TRUE(db.createList("stale"));
  ASSERT_TRUE(add("stale", R"({"gone":true})"));

  EXPECT_TRUE(db.importAll("backup.dm"));
  EXPECT_EQ(findNames("json", "{}"), everyone);
  EXPECT_EQ(findNames("compact", "{}"), everyone);
  EXPECT_EQ(db.getRecordCount("empty"), 0);
  EXPECT_EQ(db.getRecordCount("stale"), -1);  // not in the archive, so removed
  EXPECT_EQ(SPIFFS.readRaw(listPath("json")), jsonBefore);
  EXPECT_EQ(SPIFFS.readRaw(listPath("compact")), compactBefore);
  EXPECT_EQ(SPIFFS.readRaw(listPath("empty")), compactHeader());
  std::string lists = showLists();
  EXPECT_NE(lists.find("compact [compact]"), std::string::npos) << lists;
  EXPECT_NE(lists.find("\njson\r\n"), std::string::npos) << lists;
  EXPECT_EQ(lists.find("json [compact]"), std::string::npos) << lists;
  EXPECT_EQ(lists.find("stale"), std::string::npos) << lists;
  for (const char* list : {"json", "compact", "empty", "stale"}) {
    EXPECT_FALSE(SPIFFS.exists(tmpPath(list).c_str())) << list;
    EXPECT_FALSE(SPIFFS.exists(newPath(list).c_str())) << list;
  }
}

TEST_F(ImportExportTest, ImportAllReplacesListsWithSameNames) {
  seedPeople();
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  ASSERT_EQ(db.deleteRecords("people", "{}"), 5);
  ASSERT_TRUE(add("people", R"({"name":"later"})"));
  EXPECT_TRUE(db.importAll("/backup.dm"));
  EXPECT_EQ(findNames("people", "{}"), everyone);
}

TEST_F(ImportExportTest, ImportAllRejectsNonArchiveFiles) {
  seedPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  ASSERT_TRUE(db.exportList("people", "/p.bin", true));
  SPIFFS.writeRaw("/p.jsonl", "{\"a\":1}\n");
  EXPECT_FALSE(db.importAll("/missing.dm"));
  EXPECT_FALSE(db.importAll(""));
  EXPECT_FALSE(db.importAll("/p.bin"));
  EXPECT_FALSE(db.importAll("/p.jsonl"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
}

TEST_F(ImportExportTest, ImportAllRejectsTruncatedArchiveAndKeepsLists) {
  seedPeople();
  seedCompactPeople("other");
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  std::string full = SPIFFS.readRaw("/backup.dm");
  std::string before = SPIFFS.readRaw(listPath("people"));
  ASSERT_TRUE(db.createList("extra"));
  for (size_t cut : {full.size() - 1, full.size() - 4, full.size() - 9, full.size() / 2, (size_t)8, (size_t)6}) {
    SPIFFS.writeRaw("/cut.dm", full.substr(0, cut));
    EXPECT_FALSE(db.importAll("/cut.dm")) << cut;
    EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before) << cut;
    EXPECT_EQ(db.getRecordCount("other"), 5) << cut;
    EXPECT_EQ(db.getRecordCount("extra"), 0) << cut;  // not removed either
    EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str())) << cut;
    EXPECT_FALSE(SPIFFS.exists(tmpPath("other").c_str())) << cut;
    EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str())) << cut;
  }
}

TEST_F(ImportExportTest, ImportAllRejectsCorruptedArchive) {
  seedPeople();
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  std::string full = SPIFFS.readRaw("/backup.dm");
  std::string before = SPIFFS.readRaw(listPath("people"));
  auto rejects = [&](const std::string& bytes, const char* what) {
    SPIFFS.writeRaw("/bad.dm", bytes);
    Serial.reset();
    EXPECT_FALSE(db.importAll("/bad.dm")) << what;
    EXPECT_NE(Serial.output().find("ERROR:"), std::string::npos) << what;
    EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before) << what;
    EXPECT_EQ(SPIFFS.paths().size(), 3u) << what;  // people, backup.dm, bad.dm: no temp files left
  };
  // flip one byte inside a record: the checksum catches it
  std::string flipped = full;
  flipped[full.size() / 2] ^= 0x01;
  rejects(flipped, "flipped record byte");
  // wrong record count in the trailer
  std::string miscounted = full;
  miscounted[full.size() - 8] ^= 0x01;
  rejects(miscounted, "trailer count");
  // wrong checksum
  std::string badsum = full;
  badsum[full.size() - 1] ^= 0x01;
  rejects(badsum, "checksum");
  // wrong trailer marker
  std::string marker = full;
  marker[full.size() - 9] = 'X';
  rejects(marker, "trailer marker");
  // table says one list, file holds none
  rejects(buildArchive({}).replace(6, 2, u16(1)), "list count");
  // bad list names: empty, too long, invalid characters, duplicate
  rejects(buildArchive({{"a", false, {}}}, 0, {entry("a", false, 34, 34, 0, 0)}), "empty name");
  rejects(buildArchive({{"a", false, {}}}, 0, {entry("a", false, 34, 34, 0, 13)}), "name too long");
  rejects(buildArchive({{"a b", false, {}}}), "invalid name");
  rejects(buildArchive({{"a", false, {}}, {"a", false, {}}}), "duplicate name");
  // byte ranges: not starting after the table, overlapping, past the trailer, reversed
  rejects(buildArchive({{"a", false, {payloadX()}}}, 0, {entry("a", false, 35, 42, 1)}), "start after table");
  rejects(buildArchive({{"a", false, {payloadX()}}, {"b", false, {payloadX()}}}, 0,
                       {"", entry("b", false, 60, 76, 1)}), "not contiguous");
  rejects(buildArchive({{"a", false, {payloadX()}}}, 0, {entry("a", false, 34, 43, 1)}), "end past trailer");
  rejects(buildArchive({{"a", false, {payloadX()}}}, 0, {entry("a", false, 34, 33, 1)}), "reversed range");
  // record count of a list does not match its section
  rejects(buildArchive({{"a", false, {payloadX()}}}, 0, {entry("a", false, 34, 42, 2)}), "list record count");
  rejects(buildArchive({{"a", false, {payloadX()}}}, 1, {entry("a", false, 34, 42, 2)}), "list and trailer count");
  // a record that is valid MessagePack but not an object, or not MessagePack at all
  rejects(buildArchive({{"a", false, {std::string("\x01", 1)}}}), "not an object");
  rejects(buildArchive({{"a", false, {std::string("\xC1\xC1", 2)}}}), "not MessagePack");
  // a section whose frames do not add up (payload shorter than its length)
  rejects(buildArchive({{"a", false, {payloadX()}}}).replace(34, 1, std::string("\x05", 1)), "broken frame");
  // the valid archives built the same way do import
  SPIFFS.writeRaw("/good.dm", buildArchive({{"a", false, {payloadX()}}, {"b", true, {payloadX(), payloadX()}}}));
  EXPECT_TRUE(db.importAll("/good.dm"));
  EXPECT_EQ(db.getRecordCount("a"), 1);
  EXPECT_EQ(db.getRecordCount("b"), 2);
  EXPECT_TRUE(isCompactFile(listPath("b")));
  EXPECT_EQ(db.getRecordCount("people"), -1);
}

TEST_F(ImportExportTest, ArchiveBundlesAtMostTheHardMaximumNumberOfLists) {
  // the hard limit is a sanity bound well above what SPIFFS holds, but bounded
  EXPECT_GE(__QUARKDB_MAX_EXPORT_LISTS__, 256);
  EXPECT_LE(__QUARKDB_MAX_EXPORT_LISTS__, 0xFFFF);
  db.setMaxListCount(__QUARKDB_MAX_EXPORT_LISTS__ + 1);  // capped at the hard limit
  EXPECT_EQ(db.getMaxListCount(), __QUARKDB_MAX_EXPORT_LISTS__);
  for (int i = 0; i < __QUARKDB_MAX_EXPORT_LISTS__; i++) {
    SPIFFS.writeRaw(listPath("l" + std::to_string(i)), i % 2 ? "{\"i\":1}\r\n" : "");
  }
  EXPECT_TRUE(db.exportAll("/max.dm"));
  std::string archive = SPIFFS.readRaw("/max.dm");
  EXPECT_EQ(archive.substr(6, 2), u16(__QUARKDB_MAX_EXPORT_LISTS__));
  SPIFFS.writeRaw(listPath("one-more"), "");
  Serial.reset();
  EXPECT_FALSE(db.exportAll("/more.dm"));
  EXPECT_NE(Serial.output().find("Too many lists to export"), std::string::npos) << Serial.output();
  EXPECT_FALSE(SPIFFS.exists("/more.dm"));
  // an archive claiming more lists than the limit is refused before anything is read
  SPIFFS.writeRaw("/bad.dm", buildArchive({}).replace(6, 2, u16(__QUARKDB_MAX_EXPORT_LISTS__ + 1)));
  Serial.reset();
  EXPECT_FALSE(db.importAll("/bad.dm"));
  EXPECT_NE(Serial.output().find("too many lists"), std::string::npos) << Serial.output();
  EXPECT_EQ(db.getRecordCount("one-more"), 0);  // nothing removed
  // the archive at the limit restores everything
  ASSERT_TRUE(db.removeAllLists());
  EXPECT_TRUE(db.importAll("/max.dm"));
  EXPECT_EQ(db.getRecordCount("l1"), 1);
  EXPECT_EQ(db.getRecordCount("l" + std::to_string(__QUARKDB_MAX_EXPORT_LISTS__ - 2)), 0);
  EXPECT_EQ(db.getRecordCount("one-more"), -1);
}

TEST_F(ImportExportTest, ImportAllCleansUpStaleRewriteFilesOfEveryList) {
  seedPeople();
  ASSERT_TRUE(db.createList("other"));
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  // leftovers of interrupted rewrites: for a list in the archive and one not in it
  SPIFFS.writeRaw(tmpPath("people"), "junk");
  SPIFFS.writeRaw(newPath("other"), "{\"name\":\"zed\"}\r\n");
  ASSERT_TRUE(db.deleteList("other"));  // "other" is now only a stale .new
  SPIFFS.writeRaw(newPath("other"), "{\"name\":\"zed\"}\r\n");
  SPIFFS.writeRaw(newPath("stale"), "{\"name\":\"zed\"}\r\n");
  EXPECT_TRUE(db.importAll("/backup.dm"));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_EQ(db.getRecordCount("other"), 0);     // from the archive, not the stale .new
  EXPECT_EQ(db.getRecordCount("stale"), -1);    // not in the archive: removed, .new and all
  EXPECT_EQ(SPIFFS.paths(), (std::vector<std::string>{"/__quarkdb__/other.jsonl", "/__quarkdb__/people.jsonl", "/backup.dm"}));
}

TEST_F(ImportExportTest, ImportAllFailsWhenTempCannotBeWrittenAndKeepsLists) {
  seedPeople();
  seedCompactPeople("other");
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  std::string before = SPIFFS.readRaw(listPath("people"));
  ASSERT_TRUE(db.createList("extra"));
  SPIFFS.failOpen("w");
  EXPECT_FALSE(db.importAll("/backup.dm"));
  SPIFFS.failOpen("w", false);
  SPIFFS.failWriteAfter(200);
  EXPECT_FALSE(db.importAll("/backup.dm"));
  SPIFFS.unlimitedWrites();
  SPIFFS.failRename();
  EXPECT_FALSE(db.importAll("/backup.dm"));
  SPIFFS.failRename(false);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_EQ(db.getRecordCount("other"), 5);
  EXPECT_EQ(db.getRecordCount("extra"), 0);
  EXPECT_EQ(SPIFFS.paths().size(), 4u);  // three lists + the archive
}

TEST_F(ImportExportTest, ImportAllPowerLossWhileStagingKeepsLists) {
  seedPeople();
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  ASSERT_TRUE(db.createList("extra"));
  std::string before = SPIFFS.readRaw(listPath("people"));
  SPIFFS.powerLossAfterOpen("w");
  EXPECT_FALSE(db.importAll("/backup.dm"));
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_EQ(db.getRecordCount("extra"), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
}

TEST_F(ImportExportTest, ImportAllPowerLossWhileInstallingRollsForward) {
  seedPeople();
  seedCompactPeople("other");
  ASSERT_TRUE(db.exportAll("/backup.dm"));
  ASSERT_EQ(db.deleteRecords("people", "{}"), 5);
  ASSERT_EQ(db.deleteRecords("other", "{}"), 5);
  SPIFFS.powerLossOnRemove(/*partial=*/true);  // cut during the first remove of the commit phase
  EXPECT_FALSE(db.importAll("/backup.dm"));
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  // every list from the archive is installed on its next access
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_EQ(findNames("other", "{}"), everyone);
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("other").c_str()));
}

TEST_F(ImportExportTest, RemoveAllLists) {
  seedPeople();
  seedCompactPeople("other");
  SPIFFS.writeRaw(newPath("pending"), "{\"name\":\"ann\"}\r\n");
  SPIFFS.writeRaw("/keep.txt", "not a list");
  EXPECT_TRUE(db.removeAllLists());
  EXPECT_EQ(SPIFFS.paths(), (std::vector<std::string>{"/keep.txt"}));
  EXPECT_TRUE(db.removeAllLists());  // nothing to do is fine
}

// ---------------------------------------------------------------- cli ----

class ImportExportCommandLineTest : public ImportExportTest {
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

TEST_F(ImportExportCommandLineTest, ExportAndImportList) {
  seedPeople();
  EXPECT_TRUE(has(cli("QUARKDB>db.exportList(\"people\",\"people.jsonl\" , false)"), "Successfully exported 5 records ->people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportList(\"people\", \"people.bin\", true)"), "Successfully exported 5 records ->people"));
  EXPECT_TRUE(isCompactFile("/people.bin"));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"copy1\",\"people.jsonl\" , false)"), "Successfully imported 5 records ->copy1"));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"copy2\", \"/people.bin\", true)"), "Successfully imported 5 records ->copy2"));
  EXPECT_EQ(findNames("copy1", "{}"), everyone);
  EXPECT_EQ(findNames("copy2", "{}"), everyone);
  EXPECT_TRUE(isCompactFile(listPath("copy2")));
  // the compact flag defaults to false
  EXPECT_TRUE(has(cli("QUARKDB>db.exportList(\"people\", \"p2.jsonl\")"), "Successfully exported 5 records ->people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"copy3\", \"p2.jsonl\")"), "Successfully imported 5 records ->copy3"));
  EXPECT_EQ(db.getRecordCount("copy3"), 5);
}

TEST_F(ImportExportCommandLineTest, ExportAndImportListFailures) {
  seedPeople();
  EXPECT_TRUE(has(cli("QUARKDB>db.exportList(\"ghost\", \"g.jsonl\", false)"), "Failed to export ->ghost"));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"people\", \"missing.jsonl\", false)"), "Failed to import ->people"));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"people\", \"missing.jsonl\", maybe)"), "Use true or false"));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"people\", \"missing.jsonl\", \"true\")"), "Use true or false"));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"people\")"), "Use db.importList("));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(people, \"x.jsonl\")"), "Use db.importList("));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportList(\"people\", x.jsonl)"), "Use db.exportList("));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportList(\"bad name\", \"x.jsonl\")"), "alphanumeric"));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportList(\"people\", \"x.jsonl\""), "Use valid command"));
  EXPECT_EQ(db.getRecordCount("people"), 5);
  EXPECT_FALSE(SPIFFS.exists("/x.jsonl"));
}

TEST_F(ImportExportCommandLineTest, ExportAllAndImportAll) {
  seedPeople();
  seedCompactPeople("other");
  EXPECT_TRUE(has(cli("QUARKDB>db.exportAll(\"quarkdb-export.dm\")"), "Successfully exported 2 lists ->quarkdb-export.dm"));
  EXPECT_TRUE(SPIFFS.exists("/quarkdb-export.dm"));
  cli("QUARKDB>db.delete(\"people\")");
  cli("QUARKDB>db.create(\"stale\")");
  EXPECT_TRUE(has(cli("QUARKDB>db.importAll(\"quarkdb-export.dm\")"), "Successfully imported 2 lists ->quarkdb-export.dm"));
  EXPECT_EQ(findNames("people", "{}"), everyone);
  EXPECT_EQ(findNames("other", "{}"), everyone);
  EXPECT_EQ(db.getRecordCount("stale"), -1);
  std::string lists = cli("QUARKDB>show lists");
  EXPECT_TRUE(has(lists, "Lists found are..\nother [compact]\npeople")) << lists;
}

TEST_F(ImportExportCommandLineTest, ExportAllAndImportAllFailures) {
  seedPeople();
  EXPECT_TRUE(has(cli("QUARKDB>db.importAll(\"missing.dm\")"), "Failed to import all lists ->missing.dm"));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportAll(\"/__quarkdb__/x.dm\")"), "Failed to export all lists ->/__quarkdb__/x.dm"));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportAll(x.dm)"), "Use db.exportAll("));
  EXPECT_TRUE(has(cli("QUARKDB>db.importAll()"), "Use db.importAll("));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportAll(\"a.dm\", \"b.dm\")"), "Use db.exportAll("));
  EXPECT_EQ(db.getRecordCount("people"), 5);
}

TEST_F(ImportExportCommandLineTest, ListsNamedLikeTheNewCommandsStillWork) {
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"importList\")"), "Successfully created ->importList"));
  EXPECT_TRUE(has(cli("QUARKDB>db.importList.add({\"a\":1})"), "Successfully added to ->importList"));
  EXPECT_TRUE(has(cli("QUARKDB>db.create(\"exportAll\", true)"), "Successfully created ->exportAll"));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportAll.add({\"a\":1})"), "Successfully added to ->exportAll"));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportAll.count()"), "Total Count -> 1"));
  EXPECT_TRUE(has(cli("QUARKDB>db.exportList(\"exportAll\", \"e.bin\", true)"), "Successfully exported 1 records ->exportAll"));
}

// ------------------------------------------ exportLists / importLists ----
// Archive of only some lists, and import of only some lists of an archive
// (used by the cloud "pushExport"/"pushImport" tasks with a "lists" array).
// The processors are driven directly; they share the mocked SPIFFS with db.

class ArchiveSubsetTest : public ImportExportTest {
 protected:
  void SetUp() override {
    ImportExportTest::SetUp();
    seedPeople("p1");
    seedCompactPeople("p2");
    ASSERT_TRUE(db.createTimedList("ts"));
    ASSERT_TRUE(add("ts", R"({"_ts":1000,"v":1})"));
    ASSERT_TRUE(add("ts", R"({"_ts":2000,"v":2})"));
  }
  // Names in an archive's table of contents
  static std::vector<std::string> tableNames(const std::string& archive) {
    std::vector<std::string> out;
    size_t count = static_cast<unsigned char>(archive[6]) | (static_cast<unsigned char>(archive[7]) << 8);
    for (size_t i = 0; i < count; i++) {
      size_t at = 8 + i * 26;
      out.push_back(archive.substr(at + 1, static_cast<unsigned char>(archive[at])));
    }
    return out;
  }
  DBReadProcessor reader{QUARKDB_SPIFFS_FILE_TYPE};
  DBWriteProcessor writer{QUARKDB_SPIFFS_FILE_TYPE};
};

TEST_F(ArchiveSubsetTest, ExportListsWritesOnlyTheNamedListsInTheGivenOrder) {
  EXPECT_EQ(reader.exportLists("/part.dm", {"ts", "p1"}), 2);
  EXPECT_EQ(tableNames(SPIFFS.readRaw("/part.dm")), (std::vector<std::string>{"ts", "p1"}));
  // Readable by a full import
  ASSERT_TRUE(db.removeAllLists());
  EXPECT_TRUE(db.importAll("/part.dm"));
  EXPECT_EQ(findNames("p1", "{}"), everyone);
  EXPECT_TRUE(db.isTimestampList("ts"));
  EXPECT_EQ(db.getRecordCount("p2"), -1);
}

TEST_F(ArchiveSubsetTest, ExportListsMatchesExportAllForEveryList) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  std::vector<std::string> order = tableNames(SPIFFS.readRaw("/all.dm"));
  std::vector<String> names(order.begin(), order.end());
  EXPECT_EQ(reader.exportLists("/same.dm", names), 3);
  EXPECT_EQ(SPIFFS.readRaw("/same.dm"), SPIFFS.readRaw("/all.dm"));
}

TEST_F(ArchiveSubsetTest, ExportListsRejectsMissingDuplicateAndInvalidNames) {
  EXPECT_EQ(reader.exportLists("/x.dm", {"p1", "ghost"}), -1);
  EXPECT_EQ(reader.exportLists("/x.dm", {"p1", "p1"}), -1);
  EXPECT_EQ(reader.exportLists("/x.dm", {"bad name"}), -1);
  EXPECT_EQ(reader.exportLists("/__quarkdb__/x.dm", {"p1"}), -1);
  EXPECT_FALSE(SPIFFS.exists("/x.dm"));
}

TEST_F(ArchiveSubsetTest, ImportListsReplacesOnlyTheNamedLists) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  ASSERT_EQ(db.deleteRecords("p1", "{}"), 5);
  ASSERT_EQ(db.deleteRecords("p2", "{}"), 5);
  ASSERT_TRUE(db.createList("local"));
  EXPECT_EQ(writer.importLists("/all.dm", {"p1"}), 1);
  EXPECT_EQ(findNames("p1", "{}"), everyone);
  EXPECT_EQ(db.getRecordCount("p2"), 0) << "p2 is in the archive but not in the subset";
  EXPECT_EQ(db.getRecordCount("local"), 0) << "lists outside the archive are kept";
  EXPECT_TRUE(db.isTimestampList("ts"));
}

TEST_F(ArchiveSubsetTest, ImportListsKeepsTheFormatOfEachList) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  ASSERT_TRUE(db.removeAllLists());
  EXPECT_EQ(writer.importLists("/all.dm", {"p2", "ts"}), 2);
  EXPECT_TRUE(isCompactFile(listPath("p2")));
  EXPECT_TRUE(db.isTimestampList("ts"));
  JsonDocument r;
  EXPECT_EQ(db.getRecords("ts", "{}", 1500, QUARKDB_TS_OPEN_END, true, &r), 1);
  EXPECT_EQ(db.getRecordCount("p1"), -1);
}

TEST_F(ArchiveSubsetTest, ImportListsRefusesBadSubsetsAndChangesNothing) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  ASSERT_EQ(db.deleteRecords("p1", "{}"), 5);
  EXPECT_EQ(writer.importLists("/all.dm", {"p1", "nothere"}), -1);
  EXPECT_EQ(writer.importLists("/all.dm", {"p1", "p1"}), -1);
  EXPECT_EQ(writer.importLists("/all.dm", {"bad name"}), -1);
  EXPECT_EQ(writer.importLists("/all.dm", {}), -1);
  EXPECT_EQ(writer.importLists("/missing.dm", {"p1"}), -1);
  EXPECT_EQ(db.getRecordCount("p1"), 0);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("p1").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("p1").c_str()));
}

TEST_F(ArchiveSubsetTest, ImportListsChecksTheWholeArchive) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  std::string archive = SPIFFS.readRaw("/all.dm");
  // Damage the last section (not p1's) and import p1 only
  archive[archive.size() - 12] ^= 0x5A;
  SPIFFS.writeRaw("/all.dm", archive);
  ASSERT_EQ(db.deleteRecords("p1", "{}"), 5);
  EXPECT_EQ(writer.importLists("/all.dm", {"p1"}), -1);
  EXPECT_EQ(db.getRecordCount("p1"), 0);
}

TEST_F(ArchiveSubsetTest, ImportListsCountsOnlyNewListsAgainstTheLimit) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  db.setMaxListCount(3);
  writer.setMaxListCount(3);
  // Replacing existing lists never needs room
  EXPECT_EQ(writer.importLists("/all.dm", {"p1", "p2", "ts"}), 3);
  ASSERT_TRUE(db.deleteList("p2"));
  ASSERT_TRUE(db.createList("other"));
  // p2 would be a fourth list
  EXPECT_EQ(writer.importLists("/all.dm", {"p2"}), -1);
  ASSERT_TRUE(db.deleteList("other"));
  EXPECT_EQ(writer.importLists("/all.dm", {"p2"}), 1);
}

TEST_F(ArchiveSubsetTest, ImportListsAcceptsAnArchiveLargerThanTheListLimit) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  writer.setMaxListCount(1);
  ASSERT_TRUE(db.deleteList("p2"));
  ASSERT_TRUE(db.deleteList("ts"));
  EXPECT_EQ(writer.importLists("/all.dm", {"p1"}), 1);
  EXPECT_EQ(writer.importAll("/all.dm"), -1) << "a full import still has to fit";
}

TEST_F(ArchiveSubsetTest, ImportListsPowerLossWhileInstallingRollsForward) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  ASSERT_EQ(db.deleteRecords("p1", "{}"), 5);
  ASSERT_EQ(db.deleteRecords("p2", "{}"), 5);
  SPIFFS.powerLossOnRemove(/*partial=*/true);
  EXPECT_EQ(writer.importLists("/all.dm", {"p1", "p2"}), -1);
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(findNames("p1", "{}"), everyone);
  EXPECT_EQ(findNames("p2", "{}"), everyone);
  EXPECT_FALSE(SPIFFS.exists(newPath("p1").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("p2").c_str()));
}

TEST_F(ArchiveSubsetTest, ImportListsPowerLossWhileStagingKeepsLists) {
  ASSERT_TRUE(db.exportAll("/all.dm"));
  ASSERT_EQ(db.deleteRecords("p1", "{}"), 5);
  SPIFFS.powerLossAfterOpen("w");
  EXPECT_EQ(writer.importLists("/all.dm", {"p1"}), -1);
  SPIFFS.powerOn();
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_EQ(db.getRecordCount("p1"), 0);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("p1").c_str()));
}
