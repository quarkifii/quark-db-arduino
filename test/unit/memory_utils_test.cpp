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

// Memory rules of the cache in isolation: limit clamping, the record byte
// budget and the free heap headroom.
#include "test_helpers.h"

#include <climits>

class MemoryUtilsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Serial.reset();
    ESP.reset();
  }
};

TEST_F(MemoryUtilsTest, ClampMaxCachedLists) {
  EXPECT_EQ(DBMemoryUtils::clampMaxCachedLists(1), 1);
  EXPECT_EQ(DBMemoryUtils::clampMaxCachedLists(0), 0);
  EXPECT_EQ(DBMemoryUtils::clampMaxCachedLists(-3), 0);
  EXPECT_EQ(DBMemoryUtils::clampMaxCachedLists(__QUARKDB_SYSTEM_MAX_CACHED_LISTS__), __QUARKDB_SYSTEM_MAX_CACHED_LISTS__);
  EXPECT_EQ(Serial.output(), "");
  EXPECT_EQ(DBMemoryUtils::clampMaxCachedLists(__QUARKDB_SYSTEM_MAX_CACHED_LISTS__ + 1), __QUARKDB_SYSTEM_MAX_CACHED_LISTS__);
  EXPECT_NE(Serial.output().find("WARN:Max cached lists limited to system limit"), std::string::npos);
}

TEST_F(MemoryUtilsTest, ClampMaxCacheRecordsSize) {
  EXPECT_EQ(DBMemoryUtils::clampMaxCacheRecordsSize(100), 100);
  EXPECT_EQ(DBMemoryUtils::clampMaxCacheRecordsSize(-1), 0);
  EXPECT_EQ(DBMemoryUtils::clampMaxCacheRecordsSize(__QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__), __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__);
  EXPECT_EQ(Serial.output(), "");
  EXPECT_EQ(DBMemoryUtils::clampMaxCacheRecordsSize(INT_MAX), __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__);
  EXPECT_NE(Serial.output().find("WARN:Max cache records size limited to system limit"), std::string::npos);
}

TEST_F(MemoryUtilsTest, Budget) {
  EXPECT_EQ(DBMemoryUtils::remainingBudget(0, 100), 100u);
  EXPECT_EQ(DBMemoryUtils::remainingBudget(40, 100), 60u);
  EXPECT_EQ(DBMemoryUtils::remainingBudget(100, 100), 0u);
  EXPECT_EQ(DBMemoryUtils::remainingBudget(150, 100), 0u);  // limit lowered below use
  EXPECT_EQ(DBMemoryUtils::remainingBudget(0, -5), 0u);
  EXPECT_TRUE(DBMemoryUtils::withinBudget(0, 100));
  EXPECT_TRUE(DBMemoryUtils::withinBudget(100, 100));
  EXPECT_FALSE(DBMemoryUtils::withinBudget(101, 100));
  EXPECT_TRUE(DBMemoryUtils::withinBudget(0, 0));
  EXPECT_FALSE(DBMemoryUtils::withinBudget(1, 0));
  EXPECT_FALSE(DBMemoryUtils::withinBudget(1, -5));
  EXPECT_TRUE(DBMemoryUtils::fitsBudget(40, 60, 100));
  EXPECT_FALSE(DBMemoryUtils::fitsBudget(40, 61, 100));
  EXPECT_TRUE(DBMemoryUtils::fitsBudget(100, 0, 100));
  EXPECT_FALSE(DBMemoryUtils::fitsBudget(101, 0, 100));
  EXPECT_FALSE(DBMemoryUtils::fitsBudget(0, 1, 0));
}

TEST_F(MemoryUtilsTest, ListSlots) {
  EXPECT_TRUE(DBMemoryUtils::listSlotFree(0, 1));
  EXPECT_FALSE(DBMemoryUtils::listSlotFree(1, 1));
  EXPECT_FALSE(DBMemoryUtils::listSlotFree(0, 0));
}

TEST_F(MemoryUtilsTest, HeapHeadroom) {
  EXPECT_EQ(DBMemoryUtils::getFreeHeap(), EspClass::kDefaultFreeHeap);
  EXPECT_TRUE(DBMemoryUtils::heapAllows(0));
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__ + __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__ * __QUARKDB_CACHE_HEAP_FACTOR__);
  EXPECT_TRUE(DBMemoryUtils::heapAllows(__QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__));
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__);
  EXPECT_TRUE(DBMemoryUtils::heapAllows(0));
  EXPECT_FALSE(DBMemoryUtils::heapAllows(1));
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__ + 100 * __QUARKDB_CACHE_HEAP_FACTOR__);
  EXPECT_TRUE(DBMemoryUtils::heapAllows(100));
  EXPECT_FALSE(DBMemoryUtils::heapAllows(101));
  ESP.setFreeHeap(__QUARKDB_CACHE_MIN_FREE_HEAP__ - 1);
  EXPECT_FALSE(DBMemoryUtils::heapAllows(0));
}
