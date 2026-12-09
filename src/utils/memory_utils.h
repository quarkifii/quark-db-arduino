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

// Memory rules of the cache: how much of the heap cached lists may take,
// the limits a sketch may set and the clamping of those limits.
#ifndef QUARK_DB_MEMORY_UTILS_H
#define QUARK_DB_MEMORY_UTILS_H

// Cached lists (see cache/cache_manager.h). Defaults used until changed with
// setMaxCachedList() / setMaxCacheRecordsSize(), and the hard system limits
// those setters are clamped to. The limits are deliberately small: the heap
// on an ESP8266 is about 40 KB and every cached byte is taken from it.
#define __QUARKDB_MAX_CACHED_LISTS__  2
#define __QUARKDB_MAX_CACHE_RECORDS_SIZE__  4096
// Free heap (ESP.getFreeHeap()) that must remain after a list is loaded into
// the cache, so caching never starves the rest of the sketch.
#if defined (ESP8266)
#define __QUARKDB_SYSTEM_MAX_CACHED_LISTS__  4
#define __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__  16384
#define __QUARKDB_CACHE_MIN_FREE_HEAP__  8192
#else
#define __QUARKDB_SYSTEM_MAX_CACHED_LISTS__  8
#define __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__  65536
#define __QUARKDB_CACHE_MIN_FREE_HEAP__  16384
#endif
// Heap taken by records held as JSON objects, relative to their JSON text
// (a slot per value plus the strings; keys are shared between records)
#define __QUARKDB_CACHE_HEAP_FACTOR__  2

#include <Arduino.h>

class DBMemoryUtils {
  public:
    static uint32_t getFreeHeap();
    static bool heapAllows(size_t bytes);
    static int clampMaxCachedLists(int maxCachedLists);
    static int clampMaxCacheRecordsSize(int maxCacheRecordsSize);
    static size_t remainingBudget(size_t usedBytes, int maxCacheRecordsSize);
    static bool withinBudget(size_t usedBytes, int maxCacheRecordsSize);
    static bool fitsBudget(size_t usedBytes, size_t bytes, int maxCacheRecordsSize);
    static bool listSlotFree(int loadedLists, int maxCachedLists);
};

#endif
