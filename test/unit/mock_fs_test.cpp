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

// Sanity checks for the in-memory SPIFFS mock itself.
#include <gtest/gtest.h>

#include <FS.h>

class MockFSTest : public ::testing::Test {
 protected:
  void SetUp() override { SPIFFS.reset(); }
};

TEST_F(MockFSTest, WriteTruncatesAppendAppends) {
  File f = SPIFFS.open("/f", "w");
  ASSERT_TRUE(f);
  f.println("one");
  f.close();
  f = SPIFFS.open("/f", "a");
  f.print("two");
  f.close();
  EXPECT_EQ(SPIFFS.readRaw("/f"), "one\r\ntwo");
  SPIFFS.open("/f", "w").close();
  EXPECT_EQ(SPIFFS.readRaw("/f"), "");
}

TEST_F(MockFSTest, ReadLineByLine) {
  SPIFFS.writeRaw("/f", "a\nbb\n");
  File f = SPIFFS.open("/f", "r");
  EXPECT_EQ(f.readStringUntil('\n'), "a");
  EXPECT_TRUE(f.available());
  EXPECT_EQ(f.readStringUntil('\n'), "bb");
  EXPECT_FALSE(f.available());
}

TEST_F(MockFSTest, OpenMissingForReadFails) {
  EXPECT_FALSE(SPIFFS.open("/missing", "r"));
  EXPECT_FALSE(SPIFFS.exists("/missing"));
}

TEST_F(MockFSTest, FailOpenInjection) {
  SPIFFS.failOpen("w");
  EXPECT_FALSE(SPIFFS.open("/f", "w"));
  SPIFFS.failOpen("w", false);
  EXPECT_TRUE(SPIFFS.open("/f", "w"));
}

TEST_F(MockFSTest, DirectoryIteration) {
  SPIFFS.writeRaw("/d/a", "");
  SPIFFS.writeRaw("/d/b", "");
  SPIFFS.writeRaw("/e", "");
  Dir dir = SPIFFS.openDir("/d");
  ASSERT_TRUE(dir.next());
  EXPECT_EQ(dir.fileName(), "/d/a");
  ASSERT_TRUE(dir.next());
  EXPECT_EQ(dir.fileName(), "/d/b");
  EXPECT_FALSE(dir.next());

  File root = SPIFFS.open("/");
  ASSERT_TRUE(root.isDirectory());
  int n = 0;
  for (File f = root.openNextFile(); f; f = root.openNextFile()) n++;
  EXPECT_EQ(n, 3);
}

TEST_F(MockFSTest, RenameFollowsSpiffsRules) {
  SPIFFS.writeRaw("/a", "A");
  SPIFFS.writeRaw("/b", "B");
  EXPECT_FALSE(SPIFFS.rename("/a", "/b"));   // destination exists
  EXPECT_FALSE(SPIFFS.rename("/x", "/y"));   // source missing
  EXPECT_TRUE(SPIFFS.rename("/a", "/c"));
  EXPECT_FALSE(SPIFFS.exists("/a"));
  EXPECT_EQ(SPIFFS.readRaw("/c"), "A");
}

TEST_F(MockFSTest, PowerLossAfterTruncatingOpenDropsLaterWrites) {
  SPIFFS.writeRaw("/f", "old");
  SPIFFS.powerLossAfterOpen("w");
  File f = SPIFFS.open("/f", "w");
  f.print("new");
  f.close();
  EXPECT_FALSE(SPIFFS.remove("/f"));
  SPIFFS.powerOn();
  EXPECT_TRUE(SPIFFS.exists("/f"));
  EXPECT_EQ(SPIFFS.readRaw("/f"), "");   // truncated, new data never landed
}

TEST_F(MockFSTest, PathsLongerThan31CharactersCannotBeCreated) {
  std::string ok(31, 'a'), tooLong(32, 'a');
  ok[0] = tooLong[0] = '/';
  EXPECT_TRUE(SPIFFS.open(ok.c_str(), "w"));
  EXPECT_FALSE(SPIFFS.open(tooLong.c_str(), "w"));
  EXPECT_FALSE(SPIFFS.open(tooLong.c_str(), "a"));
  EXPECT_FALSE(SPIFFS.rename(ok.c_str(), tooLong.c_str()));
}

TEST_F(MockFSTest, PowerLossDuringRemoveLeavesFile) {
  SPIFFS.writeRaw("/f", "abcdef");
  SPIFFS.powerLossOnRemove(true);
  EXPECT_FALSE(SPIFFS.remove("/f"));
  SPIFFS.powerOn();
  EXPECT_EQ(SPIFFS.readRaw("/f"), "abc");
  SPIFFS.powerLossOnRemove(false);
  EXPECT_FALSE(SPIFFS.remove("/f"));
  SPIFFS.powerOn();
  EXPECT_EQ(SPIFFS.readRaw("/f"), "abc");
}

TEST_F(MockFSTest, StorageMetricsTrackFilesAndTotalBytes) {
  EXPECT_EQ(SPIFFS.totalBytes(), 1048576u);
  EXPECT_EQ(SPIFFS.usedBytes(), 0u);
  SPIFFS.setTotalBytes(65536);
  SPIFFS.writeRaw("/a", "12345");
  SPIFFS.writeRaw("/b", "678");
  EXPECT_EQ(SPIFFS.totalBytes(), 65536u);
  EXPECT_EQ(SPIFFS.usedBytes(), 8u);
  FSInfo info;
  ASSERT_TRUE(SPIFFS.info(info));
  EXPECT_EQ(info.totalBytes, 65536u);
  EXPECT_EQ(info.usedBytes, 8u);
  SPIFFS.setInfoResult(false);
  EXPECT_FALSE(SPIFFS.info(info));
}

TEST_F(MockFSTest, WriteBudgetSimulatesFullFlash) {
  SPIFFS.failWriteAfter(3);
  File f = SPIFFS.open("/f", "w");
  EXPECT_EQ(f.print("abcd"), 3u);   // fourth byte does not fit
  EXPECT_EQ(f.print("e"), 0u);
  f.close();
  EXPECT_EQ(SPIFFS.readRaw("/f"), "abc");
  SPIFFS.unlimitedWrites();
  f = SPIFFS.open("/f", "a");
  EXPECT_EQ(f.print("e"), 1u);
  f.close();
  EXPECT_EQ(SPIFFS.readRaw("/f"), "abce");
  SPIFFS.failWriteAfter(1);
  SPIFFS.reset();   // reset lifts the budget too
  f = SPIFFS.open("/g", "w");
  EXPECT_EQ(f.print("xyz"), 3u);
}

TEST_F(MockFSTest, RenameFailureInjection) {
  SPIFFS.writeRaw("/a", "A");
  SPIFFS.failRename();
  EXPECT_FALSE(SPIFFS.rename("/a", "/b"));
  EXPECT_TRUE(SPIFFS.exists("/a"));
  SPIFFS.failRename(false);
  EXPECT_TRUE(SPIFFS.rename("/a", "/b"));
  EXPECT_EQ(SPIFFS.readRaw("/b"), "A");
}

TEST_F(MockFSTest, ReadBytesAndSeekOnBinaryContent) {
  SPIFFS.writeRaw("/bin", std::string("\x00\xC1\xFF" "ab", 5));
  File f = SPIFFS.open("/bin", "r");
  char buf[5];
  EXPECT_EQ(f.readBytes(buf, 2), 2u);
  EXPECT_EQ(static_cast<unsigned char>(buf[1]), 0xC1);
  EXPECT_TRUE(f.seek(4));
  EXPECT_EQ(f.read(), 'b');
  EXPECT_EQ(f.readBytes(buf, 2), 0u);
  EXPECT_FALSE(f.seek(6));
}

TEST_F(MockFSTest, PositionTracksReadsAndSeeks) {
  SPIFFS.writeRaw("/f", "one\ntwo\nthree\n");
  File f = SPIFFS.open("/f", "r");
  EXPECT_EQ(f.position(), 0u);
  EXPECT_EQ(f.readStringUntil('\n'), "one");
  EXPECT_EQ(f.position(), 4u);
  size_t secondLine = f.position();
  EXPECT_EQ(f.readStringUntil('\n'), "two");
  EXPECT_EQ(f.position(), 8u);
  ASSERT_TRUE(f.seek(secondLine));
  EXPECT_EQ(f.position(), secondLine);
  EXPECT_EQ(f.readStringUntil('\n'), "two");
  ASSERT_TRUE(f.seek(0));
  EXPECT_EQ(f.readStringUntil('\n'), "one");
  EXPECT_FALSE(f.seek(100));
  File closed;
  EXPECT_EQ(closed.position(), 0u);
}

TEST_F(MockFSTest, BytesReadCountsPerFile) {
  SPIFFS.writeRaw("/a", "hello\nworld\n");
  SPIFFS.writeRaw("/b", "xyz");
  EXPECT_EQ(SPIFFS.bytesRead("/a"), 0u);
  File f = SPIFFS.open("/a", "r");
  f.readStringUntil('\n');
  EXPECT_EQ(SPIFFS.bytesRead("/a"), 6u);
  f.seek(f.size() - 1);
  f.read();
  EXPECT_EQ(SPIFFS.bytesRead("/a"), 7u);
  EXPECT_EQ(SPIFFS.bytesRead("/b"), 0u);
  f.close();
  SPIFFS.open("/a", "w").close();  // writing does not count
  EXPECT_EQ(SPIFFS.bytesRead("/a"), 7u);
  SPIFFS.resetStats();
  EXPECT_EQ(SPIFFS.bytesRead("/a"), 0u);
}
