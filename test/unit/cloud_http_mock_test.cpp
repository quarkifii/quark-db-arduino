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

// Sanity checks for the HTTP client mock: it has to honour the
// QuarkHttpClient contract (src/QuarkHttpClient.h) the way a real server
// behind QuarkEspHttpClient does, since the cloud task tests rely on it.
#include <gtest/gtest.h>

#include <FS.h>
#include <MockHttpClient.h>

#include <string>

class CloudHttpMockTest : public ::testing::Test {
 protected:
  void SetUp() override {
    SPIFFS.reset();
    http.reset();
    http.serve(kUrl, kContent);
  }

  // GET into a fresh SPIFFS file; returns the status, fills body/written/total
  int get(size_t from, size_t to, std::string* body = nullptr, size_t* written = nullptr, long* total = nullptr,
          const char* user = "", const char* pass = "") {
    File out = SPIFFS.open("/out.bin", "w");
    size_t w = 0;
    long t = -2;
    int status = http.getRange(kUrl, user, pass, from, to, out, &w, &t);
    out.close();
    if (body) *body = SPIFFS.readRaw("/out.bin");
    if (written) *written = w;
    if (total) *total = t;
    return status;
  }

  static constexpr const char* kUrl = "https://files.example.com/db.dm";
  const std::string kContent = "0123456789abcdefghij";  // 20 bytes
  MockHttpClient http;
};

TEST_F(CloudHttpMockTest, RangeGetReturnsPartialContentAndTotal) {
  std::string body;
  size_t written = 0;
  long total = 0;
  EXPECT_EQ(get(5, 9, &body, &written, &total), 206);
  EXPECT_EQ(body, "56789");
  EXPECT_EQ(written, 5u);
  EXPECT_EQ(total, 20);
  ASSERT_EQ(http.requests().size(), 1u);
  EXPECT_EQ(http.requests()[0].method, "GET");
  EXPECT_EQ(http.requests()[0].from, 5u);
  EXPECT_EQ(http.requests()[0].to, 9u);
  EXPECT_EQ(http.requests()[0].status, 206);
}

TEST_F(CloudHttpMockTest, RangePastTheEndIsClippedAndBeyondIs416) {
  std::string body;
  EXPECT_EQ(get(15, 99, &body), 206);
  EXPECT_EQ(body, "fghij");
  EXPECT_EQ(get(20, 30, &body), 416);
  EXPECT_EQ(body, "");
}

TEST_F(CloudHttpMockTest, UnknownUrlIs404AndWritesNothing) {
  File out = SPIFFS.open("/out.bin", "w");
  size_t written = 9;
  long total = 9;
  EXPECT_EQ(http.getRange("https://files.example.com/nope", "", "", 0, 9, out, &written, &total), 404);
  out.close();
  EXPECT_EQ(written, 0u);
  EXPECT_EQ(total, -1);
  EXPECT_EQ(SPIFFS.readRaw("/out.bin"), "");
}

TEST_F(CloudHttpMockTest, BasicAuthIsEnforcedWhenRequired) {
  http.requireAuth("dev", "secret");
  std::string body;
  EXPECT_EQ(get(0, 3, &body, nullptr, nullptr, "dev", "wrong"), 401);
  EXPECT_EQ(body, "");
  EXPECT_EQ(get(0, 3, &body, nullptr, nullptr, "dev", "secret"), 206);
  EXPECT_EQ(body, "0123");
  EXPECT_EQ(http.requests()[1].user, "dev");
  EXPECT_EQ(http.requests()[1].pass, "secret");
}

TEST_F(CloudHttpMockTest, InjectedFailuresComeFirstThenRecovery) {
  http.failNext(2, 503);
  EXPECT_EQ(get(0, 3), 503);
  EXPECT_EQ(get(0, 3), 503);
  EXPECT_EQ(get(0, 3), 206);
  http.failNext(1, -1);
  EXPECT_EQ(get(0, 3), -1);
}

TEST_F(CloudHttpMockTest, IgnoredRangeSends200WholeFileOnlyAtOffsetZero) {
  http.ignoreRange();
  std::string body;
  long total = 0;
  EXPECT_EQ(get(0, 3, &body, nullptr, &total), 200);
  EXPECT_EQ(body, kContent);
  EXPECT_EQ(total, 20);
  // Further on, a 200 reply carries the wrong bytes, so nothing is written
  EXPECT_EQ(get(4, 7, &body), 200);
  EXPECT_EQ(body, "");
  http.omitLength();
  EXPECT_EQ(get(0, 3, &body, nullptr, &total), 200);
  EXPECT_EQ(total, -1);
}

TEST_F(CloudHttpMockTest, TotalCanBeHiddenOrWrong) {
  long total = 0;
  http.hideTotal();
  EXPECT_EQ(get(0, 3, nullptr, nullptr, &total), 206);
  EXPECT_EQ(total, -1);
  http.hideTotal(false);
  http.lieAboutTotal(999);
  EXPECT_EQ(get(0, 3, nullptr, nullptr, &total), 206);
  EXPECT_EQ(total, 999);
}

TEST_F(CloudHttpMockTest, ShiftedRangeIsReportedAndWritesNothing) {
  http.shiftRange();
  std::string body;
  EXPECT_EQ(get(0, 3, &body), QUARK_HTTP_BAD_RANGE);
  EXPECT_EQ(body, "");
}

TEST_F(CloudHttpMockTest, DroppedConnectionLeavesACorrectPrefix) {
  http.dropAfter(2);
  std::string body;
  size_t written = 0;
  EXPECT_LT(get(4, 9, &body, &written), 0);
  EXPECT_EQ(body, "45");
  EXPECT_EQ(written, 2u);
  // Only the next request is cut short
  EXPECT_EQ(get(4, 9, &body), 206);
  EXPECT_EQ(body, "456789");
}

TEST_F(CloudHttpMockTest, ShortWritesToAFullFlashAreReported) {
  SPIFFS.failWriteAfter(3);
  std::string body;
  size_t written = 0;
  EXPECT_EQ(get(0, 9, &body, &written), 206);
  EXPECT_EQ(written, 3u);
  EXPECT_EQ(body, "012");
}

TEST_F(CloudHttpMockTest, ChunkedPostsAreAssembledAtTheirOffsets) {
  const uint8_t a[] = {'a', 'b', 'c'};
  const uint8_t b[] = {'d', 'e'};
  EXPECT_EQ(http.postChunk("https://u/up", "u", "p", 3, 5, b, 2), 200);
  EXPECT_EQ(http.postChunk("https://u/up", "u", "p", 0, 5, a, 3), 200);
  EXPECT_EQ(http.uploaded("https://u/up"), "abcde");
  EXPECT_EQ(http.uploadTotal("https://u/up"), 5u);
  EXPECT_EQ(http.requestCount("POST"), 2u);
  EXPECT_EQ(http.requests()[0].from, 3u);
  EXPECT_EQ(http.requests()[0].to, 4u);
  EXPECT_EQ(http.requests()[0].total, 5u);
}

TEST_F(CloudHttpMockTest, PostHonoursAuthFailuresAndUploadStatus) {
  const uint8_t a[] = {'x'};
  http.requireAuth("u", "p");
  EXPECT_EQ(http.postChunk("https://u/up", "u", "bad", 0, 1, a, 1), 401);
  EXPECT_EQ(http.uploaded("https://u/up"), "");
  http.failNext(1, 500);
  EXPECT_EQ(http.postChunk("https://u/up", "u", "p", 0, 1, a, 1), 500);
  http.setUploadStatus(201);
  EXPECT_EQ(http.postChunk("https://u/up", "u", "p", 0, 1, a, 1), 201);
  EXPECT_EQ(http.uploaded("https://u/up"), "x");
}

TEST_F(CloudHttpMockTest, ResetForgetsEverything) {
  http.requireAuth("u", "p");
  get(0, 1);
  http.reset();
  EXPECT_TRUE(http.requests().empty());
  EXPECT_EQ(get(0, 1), 404);  // files are gone too
}
