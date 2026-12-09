// The MIT License (MIT)
//
// Copyright (c) 2024 Quarkifi Technologies Pvt Ltd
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

#include "memory_utils.h"

// Free heap as reported by the core
uint32_t DBMemoryUtils::getFreeHeap() {
  return ESP.getFreeHeap();
}

// True if holding `bytes` more record bytes as JSON objects leaves at least
// __QUARKDB_CACHE_MIN_FREE_HEAP__ of free heap for the rest of the sketch
bool DBMemoryUtils::heapAllows(size_t bytes) {
  return getFreeHeap() >= (uint32_t)(bytes * __QUARKDB_CACHE_HEAP_FACTOR__) + __QUARKDB_CACHE_MIN_FREE_HEAP__;
}

// Number of lists allowed in memory, kept within 0 and the system limit
int DBMemoryUtils::clampMaxCachedLists(int maxCachedLists) {
  if (maxCachedLists < 0) {
    return 0;
  }
  if (maxCachedLists > __QUARKDB_SYSTEM_MAX_CACHED_LISTS__) {
    Serial.println("WARN:Max cached lists limited to system limit ->" + String(__QUARKDB_SYSTEM_MAX_CACHED_LISTS__));
    return __QUARKDB_SYSTEM_MAX_CACHED_LISTS__;
  }
  return maxCachedLists;
}

// Record bytes allowed in memory, kept within 0 and the system limit
int DBMemoryUtils::clampMaxCacheRecordsSize(int maxCacheRecordsSize) {
  if (maxCacheRecordsSize < 0) {
    return 0;
  }
  if (maxCacheRecordsSize > __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__) {
    Serial.println("WARN:Max cache records size limited to system limit ->" + String(__QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__));
    return __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__;
  }
  return maxCacheRecordsSize;
}

// Record bytes that may still be added before the size limit is reached
size_t DBMemoryUtils::remainingBudget(size_t usedBytes, int maxCacheRecordsSize) {
  size_t maxBytes = maxCacheRecordsSize > 0 ? (size_t)maxCacheRecordsSize : 0;
  return maxBytes > usedBytes ? maxBytes - usedBytes : 0;
}

// True if the record bytes in memory are within the size limit
bool DBMemoryUtils::withinBudget(size_t usedBytes, int maxCacheRecordsSize) {
  return usedBytes <= (maxCacheRecordsSize > 0 ? (size_t)maxCacheRecordsSize : 0);
}

// True if `bytes` more record bytes would still be within the size limit
bool DBMemoryUtils::fitsBudget(size_t usedBytes, size_t bytes, int maxCacheRecordsSize) {
  return withinBudget(usedBytes + bytes, maxCacheRecordsSize);
}

// True if one more list may be held in memory
bool DBMemoryUtils::listSlotFree(int loadedLists, int maxCachedLists) {
  return loadedLists < maxCachedLists;
}
