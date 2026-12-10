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

// Memory utilities implementation (see memory_utils.h)
#include "memory_utils.h"

size_t DBMemoryUtils::getFreeHeap() {
  #if defined (ESP8266) || defined(ESP32)
    return ESP.getFreeHeap();
  #else
    return 0;
  #endif
}

size_t DBMemoryUtils::getLargestFreeBlock() {
  #if defined (ESP8266)
    return ESP.getMaxFreeBlockSize();
  #elif defined(ESP32)
    return ESP.getMaxAllocHeap();
  #else
    return 0;
  #endif
}

size_t DBMemoryUtils::recordBufferSize(size_t fileSize, int maxRecordSize) {
  size_t bufferSize = maxRecordSize > 0 ? (size_t)maxRecordSize : 0;
  if (bufferSize > 0xFFFF) {
    bufferSize = 0xFFFF;
  }
  if (fileSize < bufferSize) {
    bufferSize = fileSize;
  }
  return bufferSize;
}

size_t DBMemoryUtils::heapNeededFor(size_t blockSize, int maxRecordSize) {
  size_t recordSize = maxRecordSize > 0 ? (size_t)maxRecordSize : 0;
  return blockSize + recordSize * __QUARKDB_HEAP_PER_RECORD_BYTE__ + __QUARKDB_HEAP_HEADROOM__;
}

bool DBMemoryUtils::hasHeapFor(size_t blockSize, int maxRecordSize, String fileName) {
  size_t needed = heapNeededFor(blockSize, maxRecordSize);
  size_t freeHeap = getFreeHeap();
  if (getLargestFreeBlock() >= blockSize && freeHeap >= needed) {
    return true;
  }
  Serial.println("ERROR:Not enough memory to load ->" + fileName + " (needs " + String((unsigned long)needed)
                 + " bytes, free " + String((unsigned long)freeHeap) + ")");
  return false;
}

// Whether `bytes` can be allocated while leaving __QUARKDB_MIN_FREE_HEAP__
// untouched for the core. Checked before every repeated allocation (a
// record document, an aggregate group) so a list that is too big for the
// remaining heap ends in an error instead of an out of memory reboot loop.
// The largest free block is checked too, since a fragmented heap can have
// the total but not the room.
bool DBMemoryUtils::hasHeapRoom(size_t bytes) {
  size_t needed = bytes + __QUARKDB_MIN_FREE_HEAP__;
#if defined (ESP8266) || defined(ESP32)
  return getFreeHeap() >= needed && getLargestFreeBlock() >= bytes;
#else
  (void)needed;
  return true;
#endif
}

// Whether the heap can take the parsed form of one record, checked before
// every JsonDocument a list scan creates. ArduinoJson needs roughly twice
// the text/frame size for the document. A record that does not fit is an
// error: skipping it would silently change the result, and parsing it anyway
// could exhaust the heap and reboot the board.
bool DBMemoryUtils::hasRoomForRecord(size_t recordBytes) {
  if (hasHeapRoom(recordBytes * 2)) {
    return true;
  }
  Serial.println("ERROR: Not enough free memory to read a record of " + String((unsigned long)recordBytes) + " bytes");
  return false;
}

bool DBMemoryUtils::hasRoomForRecord(const String& jsonString) {
  return hasRoomForRecord(jsonString.length());
}

// A json path used as an aggregate or group by element: not empty and not
// longer than __QUARKDB_MAX_JSON_PATH_LEN__, so a stray command cannot make
// the navigator churn through an unbounded string on every record
bool DBMemoryUtils::validateJsonPath(const String& path) {
  return path.length() > 0 && path.length() <= __QUARKDB_MAX_JSON_PATH_LEN__;
}

// True if holding `bytes` more record bytes as JSON objects leaves at least
// __QUARKDB_CACHE_MIN_FREE_HEAP__ of free heap for the rest of the sketch
bool DBMemoryUtils::heapAllows(size_t bytes) {
  return getFreeHeap() >= bytes * __QUARKDB_CACHE_HEAP_FACTOR__ + __QUARKDB_CACHE_MIN_FREE_HEAP__;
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
