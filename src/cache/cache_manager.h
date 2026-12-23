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

// In-memory cache for lists.
//
// A list whose cache is enabled keeps its records in RAM as real JSON
// objects: one JsonDocument per list whose root is a JsonArray holding one
// object per record, in file order. Reads walk that array and apply the
// filter to the objects directly with DBFilterProcessor (no file access, no
// parsing), and matching records are copied into the result document as
// objects. Counts are the size of the array. One document per list, rather
// than one per record, keeps the heap in as few blocks as possible and lets
// ArduinoJson share the key strings between records.
//
// The file stays the source of truth: every write still goes to SPIFFS
// first and the memory copy is kept in step afterwards, so nothing is lost
// on a reset.
//
// The memory footprint is bounded by two limits that are shared by all lists:
//  - the number of lists held in memory at the same time
//  - the total number of record bytes (the JSON text of the records) held in
//    memory across all those lists
// and a list is only loaded (or grown) when the free heap stays above
// __QUARKDB_CACHE_MIN_FREE_HEAP__ afterwards, so caching never starves the
// rest of the sketch. A list that does not fit is never an error: it is
// simply served from the file until a later read or write finds that it fits
// again (for example after records were deleted, another list was disabled
// or the limits were raised). Disabling the cache of a list keeps it on file
// only until it is enabled again.
//
// Whether the cache of a list is enabled is persisted as an empty marker
// file "/__quarkdb__/<list>.cache", so the setting survives a reset. Nothing
// is scanned or loaded at start-up: the first read/write of a list after a
// reset looks for its marker and, if the limits and the free heap allow it,
// loads the list then. Only the limits are RAM only.
#ifndef QUARK_DB_CACHE_MANAGER_H
#define QUARK_DB_CACHE_MANAGER_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>
#include "../utils/db_utils.h"
#include "../utils/memory_utils.h"
#include "../filter/filter_processor.h"

class DBCacheManager {
  private:
    struct CachedList {
      String name;
      bool loaded;
      bool staging;
      size_t bytes;
      JsonDocument records;          // root: JsonArray of record objects
      std::vector<String> staged;    // records of a rewrite in progress
    };
    int maxCachedLists;
    int maxCacheRecordsSize;
    std::vector<CachedList*> lists;
    DBUtils* dbUtils;
    DBFilterProcessor* dbFilter;
    CachedList* find(const String& listName);
    CachedList* findOrRestore(const String& listName);
    CachedList* registerList(const String& listName);
    int loadedCount();
    size_t usedBytes();
    bool writeMarker(const String& listName);
    bool load(CachedList* list);
    void unload(CachedList* list);
    void enforceLimits();
    static bool addRecordObject(CachedList* list, const String& jsonString);
  public:
    DBCacheManager();
    ~DBCacheManager();
    DBCacheManager(const DBCacheManager&) = delete;
    DBCacheManager& operator=(const DBCacheManager&) = delete;
    // limits
    void setMaxCachedLists(int maxCachedLists);
    void setMaxCacheRecordsSize(int maxCacheRecordsSize);
    int getMaxCachedLists();
    int getMaxCacheRecordsSize();
    int getCachedListCount();
    int getCacheRecordsSize();
    // per list state
    bool enableList(String listName);
    bool disableList(String listName);
    bool isEnabled(String listName);
    bool isCached(String listName);
    bool ensureLoaded(String listName);
    void invalidate(String listName);
    void removeList(String listName);
    void restoreMarker(String listName);
    // reads served from memory (list must be cached)
    int getRecordCount(String listName);
    int getRecords(String listName, JsonObject filter, JsonDocument* resultDoc, int limitRows);
    // keeping the memory copy in step with the file
    void recordAdded(String listName, const String& jsonString, JsonObject record);
    void beginRewrite(String listName);
    void stageRecord(String listName, const String& jsonString);
    void commitRewrite(String listName);
    void abortRewrite(String listName);
    String getCacheStatus();
};

#endif
