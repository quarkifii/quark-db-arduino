// Tests for memory planning. importList() loads the whole input file and
// importAll() loads one list section of the archive at a time (the table of
// contents at the start of the archive gives every list's byte range).
// Both check the block against the free heap (mocked through
// ESP.setFreeHeap()) before allocating it: on a microcontroller a failed
// malloc() crashes instead of returning NULL. Every other operation streams
// records through a small fixed buffer and is not gated by the heap check.
#include "test_helpers.h"

#include <utils/format_utils.h>
#include <utils/memory_utils.h>

namespace {

// Heap the library plans for loading a block of `blockSize` bytes
size_t needFor(size_t blockSize, int maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__) {
  return blockSize + (size_t)maxRecordSize * __QUARKDB_HEAP_PER_RECORD_BYTE__ + __QUARKDB_HEAP_HEADROOM__;
}

bool has(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

// {"name":"<name>","blob":"xxxx..."} with a blob of `blobSize` characters
std::string bigRecord(const std::string& name, size_t blobSize) {
  return "{\"name\":\"" + name + "\",\"blob\":\"" + std::string(blobSize, 'x') + "\"}";
}

}  // namespace

class MemoryPlanningTest : public QuarkDBTest {
 protected:
  // A list whose file is far larger than a small heap
  void seedBigList(const String& list, bool compact, int records = 300) {
    ASSERT_TRUE(db.createList(list, compact));
    for (int i = 0; i < records; i++) {
      ASSERT_TRUE(add(list, bigRecord("r" + std::to_string(i), 350).c_str())) << i;
    }
  }
  // Byte range of a list section as recorded in the archive's table
  static std::pair<uint32_t, uint32_t> sectionRange(const std::string& archive, size_t index) {
    const unsigned char* e = reinterpret_cast<const unsigned char*>(archive.data()) + 8 + 26 * index;
    auto u32 = [](const unsigned char* b) { return (uint32_t)b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t)b[3] << 24); };
    return {u32(e + 14), u32(e + 18)};
  }
  static size_t largestSection(const std::string& archive) {
    size_t lists = (unsigned char)archive[6] | ((unsigned char)archive[7] << 8), largest = 0;
    for (size_t i = 0; i < lists; i++) {
      auto r = sectionRange(archive, i);
      largest = std::max(largest, (size_t)(r.second - r.first));
    }
    return largest;
  }
  std::string cli(const std::string& line) {
    Serial.reset();
    Serial.feed(line + "\n");
    db.processSerialCommand();
    return Serial.output();
  }
};

// ------------------------------------------------------------ DBUtils ----

TEST(DBMemoryUtils, RecordBufferIsBoundedByFileSizeAndMaxRecordSize) {
  DBMemoryUtils u;
  EXPECT_EQ(u.recordBufferSize(100000, 500), 500u);   // big file: one record at most
  EXPECT_EQ(u.recordBufferSize(14, 500), 14u);        // tiny file: never more than the file
  EXPECT_EQ(u.recordBufferSize(0, 500), 0u);
  EXPECT_EQ(u.recordBufferSize(1000000, 1000000), 65535u);  // a frame holds at most 65535 bytes
  EXPECT_EQ(u.recordBufferSize(100, 0), 0u);
  EXPECT_EQ(u.recordBufferSize(100, -5), 0u);
}

TEST(DBMemoryUtils, HeapNeededCoversBlockOneDocumentAndHeadroom) {
  DBMemoryUtils u;
  EXPECT_EQ(u.heapNeededFor(0, 0), (size_t)__QUARKDB_HEAP_HEADROOM__);
  EXPECT_EQ(u.heapNeededFor(10000, 500), needFor(10000, 500));
  EXPECT_EQ(u.heapNeededFor(10000, 500) - u.heapNeededFor(0, 500), 10000u);   // the block itself
  EXPECT_GT(u.heapNeededFor(0, 500), (size_t)__QUARKDB_HEAP_HEADROOM__ + 500);  // room for the parsed record
  EXPECT_EQ(u.heapNeededFor(10, -1), u.heapNeededFor(10, 0));
}

TEST(DBMemoryUtils, HasHeapForChecksTotalHeapAndLargestBlock) {
  DBMemoryUtils u;
  Serial.reset();
  ESP.setFreeHeap(needFor(20000));
  EXPECT_TRUE(u.hasHeapFor(20000, 500, "/f"));
  EXPECT_EQ(Serial.output(), "");
  ESP.setFreeHeap(needFor(20000) - 1);
  EXPECT_FALSE(u.hasHeapFor(20000, 500, "/f"));
  EXPECT_TRUE(has(Serial.output(), "Not enough memory to load ->/f")) << Serial.output();
  // plenty of heap in total, but fragmented so no block holds the buffer
  ESP.setFreeHeap(100000, 19999);
  EXPECT_FALSE(u.hasHeapFor(20000, 500, "/f"));
  ESP.setFreeHeap(100000, 20000);
  EXPECT_TRUE(u.hasHeapFor(20000, 500, "/f"));
  ESP.reset();
  EXPECT_EQ(u.getFreeHeap(), (size_t)EspClass::kDefaultFreeHeap);
  EXPECT_EQ(u.getLargestFreeBlock(), (size_t)EspClass::kDefaultFreeHeap);
}

// ------------------------------------ streaming operations are not gated --

TEST_F(MemoryPlanningTest, ReadsWritesAndExportsStreamLargeListsWithoutHeapCheck) {
  seedBigList("big", true);
  seedBigList("json", false, 50);
  size_t fileSize = SPIFFS.readRaw(listPath("big")).size();
  ASSERT_GT(fileSize, 100000u);
  ESP.setFreeHeap(6000);  // room for one record + headroom, far below anything imports accept
  Serial.reset();
  EXPECT_EQ(db.getRecordCount("big"), 300);
  JsonDocument result;
  EXPECT_EQ(db.getRecords("big", R"({"name":"r299"})", &result), 1);
  EXPECT_EQ(result[0]["blob"].as<std::string>().size(), 350u);
  EXPECT_TRUE(add("big", bigRecord("r300", 350).c_str()));
  EXPECT_EQ(update("big", R"({"name":"r0"})", R"({"name":"first"})"), 1);
  EXPECT_EQ(db.deleteRecords("big", R"({"name":"r1"})"), 1);
  EXPECT_EQ(db.getRecordCount("json"), 50);
  EXPECT_EQ(db.deleteRecords("json", R"({"name":"r5"})"), 1);
  EXPECT_TRUE(db.exportList("big", "/big.bin", true));
  EXPECT_TRUE(db.exportList("big", "/big.jsonl", false));
  EXPECT_TRUE(db.exportAll("/all.dm"));
  EXPECT_GT(SPIFFS.readRaw("/all.dm").size(), 100000u);
  EXPECT_FALSE(has(Serial.output(), "Not enough memory"));
}

// ------------------------------------------------------- importList -----

TEST_F(MemoryPlanningTest, ImportListLoadsTheWholeFileAndPlansForIt) {
  seedBigList("big", false, 100);
  ASSERT_TRUE(db.exportList("big", "/big.jsonl", false));
  ASSERT_TRUE(db.exportList("big", "/big.bin", true));
  size_t jsonSize = SPIFFS.readRaw("/big.jsonl").size();
  size_t binSize = SPIFFS.readRaw("/big.bin").size();
  ASSERT_GT(jsonSize, 30000u);
  // exactly the planned need is enough, one byte less is refused up front
  ESP.setFreeHeap(needFor(jsonSize));
  EXPECT_TRUE(db.importList("copy", "/big.jsonl", false));
  EXPECT_EQ(db.getRecordCount("copy"), 100);
  ESP.setFreeHeap(needFor(jsonSize) - 1);
  Serial.reset();
  EXPECT_FALSE(db.importList("copy2", "/big.jsonl", false));
  EXPECT_TRUE(has(Serial.output(), "Not enough memory to load ->/big.jsonl")) << Serial.output();
  EXPECT_FALSE(SPIFFS.exists(listPath("copy2").c_str()));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("copy2").c_str()));
  // the smaller compact file needs less
  ESP.setFreeHeap(needFor(binSize));
  EXPECT_TRUE(db.importList("copy2", "/big.bin", true));
  EXPECT_EQ(db.getRecordCount("copy2"), 100);
  ESP.setFreeHeap(needFor(binSize) - 1);
  EXPECT_FALSE(db.importList("copy3", "/big.bin", true));
  // the need follows the max record size too
  db.setMaxRecordSize(1000);
  ESP.setFreeHeap(needFor(binSize, 1000));
  EXPECT_TRUE(db.importList("copy3", "/big.bin", true));
  ESP.setFreeHeap(needFor(binSize, 1000) - 1);
  EXPECT_FALSE(db.importList("copy4", "/big.bin", true));
}

TEST_F(MemoryPlanningTest, ImportListRefusedLeavesExistingListUntouched) {
  seedPeople();
  std::string before = SPIFFS.readRaw(listPath("people"));
  seedBigList("big", false, 100);
  ASSERT_TRUE(db.exportList("big", "/big.jsonl", false));
  ESP.setFreeHeap(needFor(SPIFFS.readRaw("/big.jsonl").size()) - 1);
  EXPECT_FALSE(db.importList("people", "/big.jsonl", false));
  EXPECT_EQ(SPIFFS.readRaw(listPath("people")), before);
  EXPECT_EQ(findNames("people", "{}"), (Names{"alice", "bob", "carol", "dave", "erin"}));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("people").c_str()));
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

TEST_F(MemoryPlanningTest, ImportListBlockMustFitInOneFreeBlock) {
  seedBigList("big", true, 20);
  ASSERT_TRUE(db.exportList("big", "/big.bin", true));
  size_t size = SPIFFS.readRaw("/big.bin").size();
  ESP.setFreeHeap(200000, size - 1);  // fragmented heap
  EXPECT_FALSE(db.importList("copy", "/big.bin", true));
  ESP.setFreeHeap(200000, size);
  EXPECT_TRUE(db.importList("copy", "/big.bin", true));
  EXPECT_EQ(db.getRecordCount("copy"), 20);
}

TEST_F(MemoryPlanningTest, ImportListOfEmptyFileNeedsOnlyTheHeadroom) {
  SPIFFS.writeRaw("/empty.jsonl", "");
  ESP.setFreeHeap(needFor(0));
  EXPECT_TRUE(db.importList("e", "/empty.jsonl", false));
  EXPECT_EQ(db.getRecordCount("e"), 0);
  ESP.setFreeHeap(needFor(0) - 1);
  EXPECT_FALSE(db.importList("e2", "/empty.jsonl", false));  // the headroom itself is not negotiable
}

TEST_F(MemoryPlanningTest, ImportListRejectsRecordsLargerThanMaxRecordSize) {
  ASSERT_TRUE(db.createList("j"));
  ASSERT_TRUE(add("j", bigRecord("big", 600).c_str()));  // JSON lists do not enforce the limit
  ASSERT_TRUE(db.exportList("j", "/j.jsonl", false));
  db.setMaxRecordSize(1000);
  ASSERT_TRUE(db.exportList("j", "/j.bin", true));
  db.setMaxRecordSize(500);
  ESP.setFreeHeap(200000);
  Serial.reset();
  EXPECT_FALSE(db.importList("copy", "/j.jsonl", false));
  EXPECT_TRUE(has(Serial.output(), "Record 1 is larger than max record size 500")) << Serial.output();
  EXPECT_FALSE(db.importList("copy", "/j.bin", true));
  EXPECT_FALSE(SPIFFS.exists(listPath("copy").c_str()));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("copy").c_str()));
  db.setMaxRecordSize(1000);
  EXPECT_TRUE(db.importList("copy", "/j.jsonl", false));
  EXPECT_TRUE(db.importList("copy2", "/j.bin", true));
  EXPECT_EQ(db.getRecordCount("copy"), 1);
  EXPECT_EQ(db.getRecordCount("copy2"), 1);
}

// -------------------------------------------------------- importAll -----

TEST_F(MemoryPlanningTest, ImportAllLoadsOneListSectionAtATime) {
  seedBigList("a", true, 20);
  seedBigList("b", false, 20);
  seedBigList("c", true, 20);
  ASSERT_TRUE(db.exportAll("/all.dm"));
  std::string archive = SPIFFS.readRaw("/all.dm");
  size_t largest = largestSection(archive);
  ASSERT_GT(largest, 7000u);
  ASSERT_LT(largest * 3, archive.size());  // three sections plus table and trailer
  ASSERT_TRUE(db.removeAllLists());
  // enough heap for the largest section, nowhere near the whole archive
  ESP.setFreeHeap(needFor(largest));
  ASSERT_LT(ESP.getFreeHeap(), archive.size());
  Serial.reset();
  EXPECT_TRUE(db.importAll("/all.dm"));
  EXPECT_EQ(db.getRecordCount("a"), 20);
  EXPECT_EQ(db.getRecordCount("b"), 20);
  EXPECT_EQ(db.getRecordCount("c"), 20);
  EXPECT_FALSE(has(Serial.output(), "Not enough memory"));
  // one byte less than the largest section needs is refused before anything is staged
  ESP.setFreeHeap(needFor(largest) - 1);
  ASSERT_TRUE(db.createList("extra"));
  Serial.reset();
  EXPECT_FALSE(db.importAll("/all.dm"));
  EXPECT_TRUE(has(Serial.output(), "Not enough memory to load ->/all.dm")) << Serial.output();
  EXPECT_EQ(db.getRecordCount("extra"), 0);
  EXPECT_EQ(db.getRecordCount("a"), 20);
  for (const char* list : {"a", "b", "c", "extra"}) {
    EXPECT_FALSE(SPIFFS.exists(tmpPath(list).c_str())) << list;
    EXPECT_FALSE(SPIFFS.exists(newPath(list).c_str())) << list;
  }
}

TEST_F(MemoryPlanningTest, ImportAllPlansForTheLargestSectionOnly) {
  seedBigList("alpha", true, 2);   // listed first (directory order), small
  seedBigList("beta", true, 60);   // listed second, large
  ASSERT_TRUE(db.exportAll("/all.dm"));
  std::string archive = SPIFFS.readRaw("/all.dm");
  auto smallRange = sectionRange(archive, 0), largeRange = sectionRange(archive, 1);
  ASSERT_LT(smallRange.second - smallRange.first, 1000u);
  ASSERT_GT(largeRange.second - largeRange.first, 20000u);
  EXPECT_EQ(largeRange.first, smallRange.second);  // sections are contiguous and in table order
  EXPECT_EQ(archive.size(), largeRange.second + 9);  // followed only by the trailer
  size_t largest = largeRange.second - largeRange.first;
  ESP.setFreeHeap(needFor(largest));
  EXPECT_TRUE(db.importAll("/all.dm"));
  ESP.setFreeHeap(needFor(largest) - 1);
  EXPECT_FALSE(db.importAll("/all.dm"));
  // an archive of small lists only needs a small block, however many lists
  ASSERT_TRUE(db.removeAllLists());
  for (int i = 0; i < 10; i++) seedBigList(("l" + std::to_string(i)).c_str(), i % 2 == 0, 8);
  ASSERT_TRUE(db.exportAll("/many.dm"));
  ESP.setFreeHeap(needFor(largestSection(SPIFFS.readRaw("/many.dm"))));
  ASSERT_LT(ESP.getFreeHeap(), SPIFFS.readRaw("/many.dm").size());
  EXPECT_TRUE(db.importAll("/many.dm"));
  EXPECT_EQ(db.getRecordCount("l9"), 8);
}

TEST_F(MemoryPlanningTest, ImportAllOfEmptyArchiveNeedsOnlyTheHeadroom) {
  ASSERT_TRUE(db.exportAll("/empty.dm"));
  ESP.setFreeHeap(needFor(0));
  EXPECT_TRUE(db.importAll("/empty.dm"));
  ESP.setFreeHeap(needFor(0) - 1);
  EXPECT_FALSE(db.importAll("/empty.dm"));
}

TEST_F(MemoryPlanningTest, ImportAllSectionMustFitInOneFreeBlock) {
  seedBigList("a", true, 20);
  ASSERT_TRUE(db.exportAll("/all.dm"));
  size_t largest = largestSection(SPIFFS.readRaw("/all.dm"));
  ESP.setFreeHeap(200000, largest - 1);
  EXPECT_FALSE(db.importAll("/all.dm"));
  ESP.setFreeHeap(200000, largest);
  EXPECT_TRUE(db.importAll("/all.dm"));
}

// ------------------------------------------------------ large records ----

TEST_F(MemoryPlanningTest, LargeRecordsWorkWhenPlannedFor) {
  db.setMaxRecordSize(65535);
  ESP.setFreeHeap(400000);
  ASSERT_TRUE(db.createList("blobs", true));
  EXPECT_TRUE(add("blobs", bigRecord("one", 60000).c_str()));
  EXPECT_TRUE(add("blobs", bigRecord("two", 30000).c_str()));
  EXPECT_EQ(db.getRecordCount("blobs"), 2);
  JsonDocument result;
  ASSERT_EQ(db.getRecords("blobs", R"({"name":"one"})", &result), 1);
  EXPECT_EQ(result[0]["blob"].as<std::string>().size(), 60000u);
  EXPECT_EQ(update("blobs", R"({"name":"two"})", bigRecord("two", 40000).c_str()), 1);
  EXPECT_TRUE(db.exportList("blobs", "/blobs.bin", true));
  EXPECT_TRUE(db.exportList("blobs", "/blobs.jsonl", false));
  EXPECT_TRUE(db.importList("copy", "/blobs.bin", true));
  EXPECT_TRUE(db.importList("copy2", "/blobs.jsonl", false));
  EXPECT_EQ(db.getRecordCount("copy"), 2);
  EXPECT_EQ(db.getRecordCount("copy2"), 2);
  EXPECT_TRUE(db.exportAll("/all.dm"));
  EXPECT_TRUE(db.importAll("/all.dm"));
  ASSERT_EQ(db.getRecords("copy", R"({"name":"two"})", &result), 1);
  EXPECT_EQ(result[0]["blob"].as<std::string>().size(), 40000u);
  // the imports need the 100 KB block plus one 64 KB record plus headroom
  size_t section = largestSection(SPIFFS.readRaw("/all.dm"));
  ASSERT_GT(section, 100000u);
  ESP.setFreeHeap(needFor(section, 65535) - 1);
  EXPECT_FALSE(db.importAll("/all.dm"));
  EXPECT_FALSE(db.importList("copy3", "/blobs.bin", true));
  EXPECT_EQ(db.getRecordCount("copy"), 2);  // refused before anything was staged
  ESP.setFreeHeap(needFor(section, 65535));
  EXPECT_TRUE(db.importAll("/all.dm"));
}

TEST_F(MemoryPlanningTest, CompactAppendRejectsRecordLargerThanMaxRecordSize) {
  ASSERT_TRUE(db.createList("c", true));
  ASSERT_TRUE(db.createList("j"));
  Serial.reset();
  EXPECT_FALSE(add("c", bigRecord("big", 600).c_str()));
  EXPECT_TRUE(has(Serial.output(), "larger than max record size 500")) << Serial.output();
  EXPECT_EQ(db.getRecordCount("c"), 0);
  EXPECT_EQ(SPIFFS.readRaw(listPath("c")), compactHeader());
  EXPECT_TRUE(add("c", bigRecord("ok", 400).c_str()));
  // JSON lists keep their existing behaviour: the limit is not enforced there
  EXPECT_TRUE(add("j", bigRecord("big", 600).c_str()));
  // raising the limit makes the record fit
  db.setMaxRecordSize(1000);
  EXPECT_TRUE(add("c", bigRecord("big", 600).c_str()));
  EXPECT_EQ(db.getRecordCount("c"), 2);
}

TEST_F(MemoryPlanningTest, RecordsAboveALoweredMaxRecordSizeAreSkippedNeverDropped) {
  db.setMaxRecordSize(2000);
  ASSERT_TRUE(db.createList("c", true));
  ASSERT_TRUE(add("c", R"({"name":"small1"})"));
  ASSERT_TRUE(add("c", bigRecord("large", 1500).c_str()));
  ASSERT_TRUE(add("c", R"({"name":"small2"})"));
  std::string before = SPIFFS.readRaw(listPath("c"));
  ASSERT_TRUE(db.exportList("c", "/c.bin", true));
  ASSERT_TRUE(db.exportAll("/all.dm"));

  db.setMaxRecordSize(500);
  Serial.reset();
  // reads skip the record they cannot load and report it, the rest is there
  EXPECT_EQ(findNames("c", "{}"), (Names{"small1", "small2"}));
  EXPECT_EQ(db.getRecordCount("c"), 2);
  EXPECT_TRUE(has(Serial.output(), "larger than max record size, skipped")) << Serial.output();
  // writes would have to drop it, so they are refused and the list is untouched
  EXPECT_EQ(update("c", R"({"name":"small1"})", R"({"name":"x"})"), -1);
  EXPECT_EQ(db.deleteRecords("c", R"({"name":"small2"})"), -1);
  EXPECT_EQ(SPIFFS.readRaw(listPath("c")), before);
  EXPECT_FALSE(SPIFFS.exists(tmpPath("c").c_str()));
  EXPECT_FALSE(db.exportList("c", "/out.bin", true));
  EXPECT_FALSE(SPIFFS.exists("/out.bin"));
  EXPECT_FALSE(db.exportAll("/all2.dm"));
  EXPECT_FALSE(SPIFFS.exists("/all2.dm"));
  EXPECT_FALSE(db.importList("copy", "/c.bin", true));
  EXPECT_FALSE(db.importAll("/all.dm"));
  EXPECT_FALSE(SPIFFS.exists(listPath("copy").c_str()));
  EXPECT_FALSE(SPIFFS.exists(tmpPath("copy").c_str()));
  EXPECT_EQ(SPIFFS.readRaw(listPath("c")), before);
  // appending is fine: the last frame is verified without loading it
  EXPECT_TRUE(add("c", R"({"name":"small3"})"));
  EXPECT_EQ(findNames("c", "{}"), (Names{"small1", "small2", "small3"}));
  // with the limit back everything is readable and writable again
  db.setMaxRecordSize(2000);
  EXPECT_EQ(findNames("c", "{}"), (Names{"small1", "large", "small2", "small3"}));
  EXPECT_EQ(db.deleteRecords("c", R"({"name":"small3"})"), 1);
  EXPECT_TRUE(db.importList("copy", "/c.bin", true));
  EXPECT_EQ(db.getRecordCount("copy"), 3);
  EXPECT_TRUE(db.importAll("/all.dm"));
  EXPECT_EQ(SPIFFS.readRaw(listPath("c")), before);
}

TEST_F(MemoryPlanningTest, OversizedFrameAtTheEndIsNotMistakenForATornOne) {
  db.setMaxRecordSize(2000);
  ASSERT_TRUE(db.createList("c", true));
  ASSERT_TRUE(add("c", R"({"name":"small"})"));
  ASSERT_TRUE(add("c", bigRecord("large", 1500).c_str()));
  std::string before = SPIFFS.readRaw(listPath("c"));
  db.setMaxRecordSize(500);
  ASSERT_TRUE(add("c", R"({"name":"after"})"));  // no repair rewrite, nothing lost
  EXPECT_EQ(SPIFFS.readRaw(listPath("c")).substr(0, before.size()), before);
  db.setMaxRecordSize(2000);
  EXPECT_EQ(findNames("c", "{}"), (Names{"small", "large", "after"}));
}

// ---------------------------------------------------------------- cli ----

TEST_F(MemoryPlanningTest, CliMaxRecordSizeReachesTheProcessors) {
  cli("QUARKDB>db.create(\"c\", true)");
  EXPECT_TRUE(has(cli("QUARKDB>set max_record_size=20"), "Successfully set"));
  EXPECT_TRUE(has(cli("QUARKDB>db.c.add({\"name\":\"this record is longer than twenty bytes\"})"), "Failed to add into ->c"));
  EXPECT_TRUE(has(cli("QUARKDB>db.c.add({\"n\":1})"), "Successfully added to ->c"));
  EXPECT_TRUE(has(cli("QUARKDB>set max_record_size=500"), "Successfully set"));
  EXPECT_TRUE(has(cli("QUARKDB>db.c.add({\"name\":\"this record is longer than twenty bytes\"})"), "Successfully added to ->c"));
  EXPECT_TRUE(has(cli("QUARKDB>db.c.count()"), "Total Count -> 2"));
  // the import plan follows it as well
  ASSERT_TRUE(db.exportList("c", "/c.bin", true));
  size_t size = SPIFFS.readRaw("/c.bin").size();
  ESP.setFreeHeap(needFor(size, 500) - 1);
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"copy\", \"c.bin\", true)"), "Failed to import ->copy"));
  cli("QUARKDB>set max_record_size=100");
  EXPECT_TRUE(has(cli("QUARKDB>db.importList(\"copy\", \"c.bin\", true)"), "Successfully imported 2 records ->copy"));
}
