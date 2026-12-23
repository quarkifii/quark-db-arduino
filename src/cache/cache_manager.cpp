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

// In-memory cache implementation, see cache_manager.h for the design
#include "cache_manager.h"
#include "../utils/db_utils.h"
#include "../filter/filter_processor.h"
#include <ArduinoJson.h>
#include <SPI.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

DBCacheManager::DBCacheManager() {
  this->maxCachedLists = __QUARKDB_MAX_CACHED_LISTS__;
  this->maxCacheRecordsSize = __QUARKDB_MAX_CACHE_RECORDS_SIZE__;
  dbUtils = new DBUtils();
  dbFilter = new DBFilterProcessor();
}

DBCacheManager::~DBCacheManager() {
  for (size_t i = 0; i < lists.size(); i++) {
    unload(lists[i]);
    delete lists[i];
  }
  lists.clear();
  delete dbFilter;
  delete dbUtils;
}

// ------------------------------------------------------------- limits ----

// Maximum number of lists held in memory at the same time, clamped to the
// system limit. Lists beyond the new limit are dropped from memory
// (most recently enabled first) but stay enabled.
void DBCacheManager::setMaxCachedLists(int maxCachedLists) {
  this->maxCachedLists = DBMemoryUtils::clampMaxCachedLists(maxCachedLists);
  enforceLimits();
}

// Maximum number of record bytes held in memory across all cached lists,
// clamped to the system limit. Lists are dropped from memory (most recently
// enabled first) until the cache fits, but stay enabled.
void DBCacheManager::setMaxCacheRecordsSize(int maxCacheRecordsSize) {
  this->maxCacheRecordsSize = DBMemoryUtils::clampMaxCacheRecordsSize(maxCacheRecordsSize);
  enforceLimits();
}

int DBCacheManager::getMaxCachedLists() {
  return this->maxCachedLists;
}

int DBCacheManager::getMaxCacheRecordsSize() {
  return this->maxCacheRecordsSize;
}

// Number of lists currently held in memory
int DBCacheManager::getCachedListCount() {
  return loadedCount();
}

// Record bytes currently held in memory across all cached lists
int DBCacheManager::getCacheRecordsSize() {
  return (int)usedBytes();
}

DBCacheManager::CachedList* DBCacheManager::find(const String& listName) {
  for (size_t i = 0; i < lists.size(); i++) {
    if (lists[i]->name == listName) {
      return lists[i];
    }
  }
  return NULL;
}

int DBCacheManager::loadedCount() {
  int count = 0;
  for (size_t i = 0; i < lists.size(); i++) {
    if (lists[i]->loaded) {
      count++;
    }
  }
  return count;
}

size_t DBCacheManager::usedBytes() {
  size_t bytes = 0;
  for (size_t i = 0; i < lists.size(); i++) {
    if (lists[i]->loaded) {
      bytes += lists[i]->bytes;
    }
  }
  return bytes;
}

// Drops lists from memory until both limits hold again
void DBCacheManager::enforceLimits() {
  for (size_t i = lists.size(); i > 0; i--) {
    CachedList* list = lists[i - 1];
    if (!list->loaded) {
      continue;
    }
    if (loadedCount() <= maxCachedLists && DBMemoryUtils::withinBudget(usedBytes(), maxCacheRecordsSize)) {
      break;
    }
    unload(list);
  }
}

// ---------------------------------------------------------- list state ----

// Adds a list to the enabled lists (not loaded yet)
DBCacheManager::CachedList* DBCacheManager::registerList(const String& listName) {
  CachedList* list = find(listName);
  if (list != NULL) {
    return list;
  }
  list = new CachedList();
  list->name = listName;
  list->loaded = false;
  list->staging = false;
  list->bytes = 0;
  lists.push_back(list);
  return list;
}

// The list as known in memory, or, on its first access after a reset, the
// list registered again from its marker file. NULL if its cache is not
// enabled.
DBCacheManager::CachedList* DBCacheManager::findOrRestore(const String& listName) {
  CachedList* list = find(listName);
  if (list != NULL) {
    return list;
  }
  if (!dbUtils->validateListName(listName.c_str()) ||
      dbUtils->isCompactList(listName) ||
      dbUtils->isTimestampList(listName) ||
      !SPIFFS.exists(dbUtils->getCacheMarkerFileName(listName))) {
    return NULL;
  }
  return registerList(listName);
}

// Creates the marker file of a list unless it exists
bool DBCacheManager::writeMarker(const String& listName) {
  String markerFileName = dbUtils->getCacheMarkerFileName(listName);
  if (SPIFFS.exists(markerFileName)) {
    return true;
  }
  File marker = SPIFFS.open(markerFileName, "w");
  if (!marker) {
    Serial.println("ERROR:Could not persist cache setting ->" + listName);
    return false;
  }
  marker.close();
  return true;
}

// Enables the cache of an existing list, persists that with a marker file
// and loads the list when it fits. A list that does not fit yet stays
// enabled and is loaded by a later access.
bool DBCacheManager::enableList(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return false;
  }
  dbUtils->recoverList(listName);
  if (!SPIFFS.exists(dbUtils->getListFileName(listName))) {
    Serial.println("ERROR:List does not exist ->" + listName);
    return false;
  }
  if (dbUtils->isCompactList(listName) || dbUtils->isTimestampList(listName)) {
    Serial.println("ERROR:Cache is only supported for plain JSON lists ->" + listName);
    return false;
  }
  if (!writeMarker(listName)) {
    return false;
  }
  CachedList* list = registerList(listName);
  if (!list->loaded) {
    load(list);
  }
  return true;
}

// Disables the cache of a list: removes its marker file and, if the list
// is in memory, frees it. Nothing is loaded for that. False if the cache of
// the list was not enabled.
bool DBCacheManager::disableList(String listName) {
  listName.trim();
  if (find(listName) == NULL && !SPIFFS.exists(dbUtils->getCacheMarkerFileName(listName))) {
    return false;
  }
  removeList(listName);
  return true;
}

// True if the cache of the list is enabled, whether or not it has been
// loaded since the reset: the list is known in memory, or both its marker
// file and the list itself exist
bool DBCacheManager::isEnabled(String listName) {
  listName.trim();
  if (find(listName) != NULL) {
    return true;
  }
  return dbUtils->validateListName(listName.c_str()) &&
         !dbUtils->isCompactList(listName) &&
         !dbUtils->isTimestampList(listName) &&
         SPIFFS.exists(dbUtils->getCacheMarkerFileName(listName)) &&
         SPIFFS.exists(dbUtils->getListFileName(listName));
}

// True if the records of the list are currently held in memory
bool DBCacheManager::isCached(String listName) {
  listName.trim();
  CachedList* list = find(listName);
  return list != NULL && list->loaded;
}

// Called on every read/write of a list: loads an enabled list into memory
// if it is not there yet and fits. Returns true when the list is in memory.
bool DBCacheManager::ensureLoaded(String listName) {
  listName.trim();
  CachedList* list = findOrRestore(listName);
  if (list == NULL) {
    return false;
  }
  if (list->loaded) {
    return true;
  }
  return load(list);
}

// Drops the memory copy of a list but keeps its cache enabled
void DBCacheManager::invalidate(String listName) {
  listName.trim();
  CachedList* list = find(listName);
  if (list != NULL && list->loaded) {
    unload(list);
  }
}

// Forgets everything about a list, including its marker file (the cache was
// disabled, or the list was deleted or re-created)
void DBCacheManager::removeList(String listName) {
  listName.trim();
  String markerFileName = dbUtils->getCacheMarkerFileName(listName);
  if (SPIFFS.exists(markerFileName)) {
    SPIFFS.remove(markerFileName);
  }
  for (size_t i = 0; i < lists.size(); i++) {
    if (lists[i]->name == listName) {
      unload(lists[i]);
      delete lists[i];
      lists.erase(lists.begin() + i);
      return;
    }
  }
}

// Writes the marker file of an enabled list again if it was lost with the
// list (flash formatted while running), so the setting survives a reset.
// Lists whose cache is not enabled are left alone.
void DBCacheManager::restoreMarker(String listName) {
  listName.trim();
  if (find(listName) != NULL) {
    writeMarker(listName);
  }
}

// Reads the list file into memory as JSON objects, provided the list limit
// is not reached and the free heap can take the list. Gives up, leaving the
// list on file only, as soon as the records would not fit in the remaining
// cache budget, so at most the remaining budget is ever read from the file.
bool DBCacheManager::load(CachedList* list) {
  if (!DBMemoryUtils::listSlotFree(loadedCount(), maxCachedLists)) {
    return false;
  }
  if (dbUtils->isCompactList(list->name) || dbUtils->isTimestampList(list->name)) {
    return false;
  }
  String fileName = dbUtils->getListFileName(list->name);
  if (!SPIFFS.exists(fileName)) {
    return false;
  }
  File dataFile = SPIFFS.open(fileName, "r");
  if (!dataFile) {
    return false;
  }
  size_t budget = DBMemoryUtils::remainingBudget(usedBytes(), maxCacheRecordsSize);
  // The file size bounds what would be held; the budget bounds what is read
  size_t fileSize = dataFile.size();
  if (!DBMemoryUtils::heapAllows(fileSize < budget ? fileSize : budget)) {
    dataFile.close();
    return false;
  }
  list->records.clear();
  list->records.to<JsonArray>();
  list->bytes = 0;
  bool fits = true;
  while (dataFile.available()) {
    String jsonString = dataFile.readStringUntil('\n');
    jsonString.trim();
    if (jsonString == "") {
      continue;
    }
    // Corrupt lines are skipped, like the file based reads do
    JsonDocument lineDocument;
    if (deserializeJson(lineDocument, jsonString)) {
      continue;
    }
    if (list->bytes + jsonString.length() > budget || !list->records.add(lineDocument.as<JsonVariantConst>())) {
      fits = false;
      break;
    }
    list->bytes += jsonString.length();
  }
  dataFile.close();
  if (!fits || !DBMemoryUtils::heapAllows(0)) {
    unload(list);
    return false;
  }
  list->loaded = true;
  Serial.println("INFO:List cached ->" + list->name + " [" + String(list->records.size()) + " records, " + String(list->bytes) + " bytes]");
  return true;
}

// Frees the memory held by a list. The vector is swapped with an empty one
// so the heap is really given back.
void DBCacheManager::unload(CachedList* list) {
  list->records.clear();
  list->records.shrinkToFit();
  std::vector<String>().swap(list->staged);
  list->bytes = 0;
  list->loaded = false;
  list->staging = false;
}

// Parses one record and appends it as an object to the list's array.
// False (and nothing added) if the text is not a JSON document or the
// heap is exhausted.
bool DBCacheManager::addRecordObject(CachedList* list, const String& jsonString) {
  JsonDocument lineDocument;
  if (deserializeJson(lineDocument, jsonString)) {
    return false;
  }
  if (!list->records.add(lineDocument.as<JsonVariantConst>())) {
    return false;
  }
  list->bytes += jsonString.length();
  return true;
}

// ------------------------------------------------------------- reads ----

int DBCacheManager::getRecordCount(String listName) {
  listName.trim();
  CachedList* list = find(listName);
  if (list == NULL || !list->loaded) {
    return -1;
  }
  return (int)list->records.size();
}

// Same contract as DBReadProcessor::getRecords: returns the number of
// matching records and fills the result with at most limitRows of them, in
// record order. The filter is applied straight to the objects in memory and
// matches are copied into the result as objects.
int DBCacheManager::getRecords(String listName, JsonObject filter, JsonDocument* resultDocument, int limitRows) {
  listName.trim();
  CachedList* list = find(listName);
  if (list == NULL || !list->loaded) {
    return -1;
  }
  resultDocument->clear();
  JsonArray results = resultDocument->to<JsonArray>();
  int rowCount = 0;
  for (JsonVariant record : list->records.as<JsonArray>()) {
    if (dbFilter->filterParse(filter, record, false)) {
      continue;
    }
    if (++rowCount <= limitRows) {
      if (!results.add(record.as<JsonVariantConst>())) {
        Serial.println("Not enough size or incorrect json document");
        return -1;
      }
      results[results.size() - 1].remove(__QUARKDB_ROW_ID_KEY__);
    }
  }
  return rowCount;
}

// ------------------------------------------------------------ writes ----

// A record was appended to the file. It is added to the memory copy if it
// fits; otherwise the list drops out of memory and is served from the file
// until a later access finds that it fits again.
void DBCacheManager::recordAdded(String listName, const String& jsonString, JsonObject record) {
  listName.trim();
  CachedList* list = find(listName);
  if (list == NULL || !list->loaded) {
    return;
  }
  if (!DBMemoryUtils::fitsBudget(usedBytes(), jsonString.length(), maxCacheRecordsSize)) {
    unload(list);
    Serial.println("INFO:Cache size limit reached, list is now file stored only ->" + listName);
    return;
  }
  if (!DBMemoryUtils::heapAllows(jsonString.length()) || !list->records.add(record)) {
    unload(list);
    Serial.println("INFO:Low free heap, list is now file stored only ->" + listName);
    return;
  }
  list->bytes += jsonString.length();
}

// A rewrite of the list file (update/delete) starts: the records that are
// written to the new file are staged with stageRecord() and replace the
// memory copy on commitRewrite(). Nothing is staged for a list that is not
// in memory.
void DBCacheManager::beginRewrite(String listName) {
  listName.trim();
  CachedList* list = find(listName);
  if (list == NULL || !list->loaded) {
    return;
  }
  list->staged.clear();
  list->staging = true;
}

void DBCacheManager::stageRecord(String listName, const String& jsonString) {
  listName.trim();
  CachedList* list = find(listName);
  if (list == NULL || !list->staging) {
    return;
  }
  list->staged.push_back(jsonString);
}

// The new file is in place: the staged records become the memory copy
void DBCacheManager::commitRewrite(String listName) {
  listName.trim();
  CachedList* list = find(listName);
  if (list == NULL || !list->staging) {
    return;
  }
  list->staging = false;
  size_t others = usedBytes() - list->bytes;
  size_t bytes = 0;
  for (size_t i = 0; i < list->staged.size(); i++) {
    bytes += list->staged[i].length();
  }
  if (!DBMemoryUtils::fitsBudget(others, bytes, maxCacheRecordsSize)) {
    unload(list);
    Serial.println("INFO:Cache size limit reached, list is now file stored only ->" + listName);
    return;
  }
  list->records.clear();
  list->records.to<JsonArray>();
  list->bytes = 0;
  bool ok = true;
  for (size_t i = 0; ok && i < list->staged.size(); i++) {
    ok = addRecordObject(list, list->staged[i]);
  }
  std::vector<String>().swap(list->staged);
  if (!ok || !DBMemoryUtils::heapAllows(0)) {
    unload(list);
    Serial.println("INFO:Low free heap, list is now file stored only ->" + listName);
  }
}

// The rewrite did not happen: the memory copy is left as it was
void DBCacheManager::abortRewrite(String listName) {
  listName.trim();
  CachedList* list = find(listName);
  if (list == NULL || !list->staging) {
    return;
  }
  list->staging = false;
  std::vector<String>().swap(list->staged);
}

// Status report used by the CLI
String DBCacheManager::getCacheStatus() {
  String status = "Cache status [max lists : " + String(maxCachedLists) + ", max records size : " + String(maxCacheRecordsSize) +
                  " bytes, cached lists : " + String(loadedCount()) + ", cached records size : " + String(usedBytes()) + " bytes]";
  for (size_t i = 0; i < lists.size(); i++) {
    CachedList* list = lists[i];
    if (list->loaded) {
      status = status + "\n" + list->name + " : cached [" + String(list->records.size()) + " records, " + String(list->bytes) + " bytes]";
    } else {
      status = status + "\n" + list->name + " : enabled, file stored only";
    }
  }
  return status;
}
