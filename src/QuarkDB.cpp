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

//This is the main interface class to be used for QuarkDB operations
#include "QuarkDB.h"
#include "reader/read_processor.h"
#include "writer/write_processor.h"
#include <ArduinoJson.h>
#include <SPI.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

QuarkDB::QuarkDB() {
  this->fileMode = 0;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  this->maxListCount = __QUARKDB_MAX_LIST_COUNT__;
  this->readProcessor = nullptr;
  this->writeProcessor = nullptr;
  this->commandParser = nullptr;
  this->cacheManager = nullptr;
  syncManager.init(&oplog);
  syncManager.setCoreConfig(this->maxRecords, this->maxRecordSize, this->maxListCount);
}

QuarkDB::~QuarkDB() {
  release();
}

// Frees the helpers created by init()
void QuarkDB::release() {
  delete commandParser;
  delete readProcessor;
  delete writeProcessor;
  delete cacheManager;
  commandParser = NULL;
  readProcessor = NULL;
  writeProcessor = NULL;
  cacheManager = NULL;
}

// Initialises the DB. Calling it again starts over like a reset does: the
// cache limits return to their defaults and the memory copies are dropped.
// Lists whose cache was enabled stay enabled (the setting is persisted on
// SPIFFS) and are loaded again on their first read/write.
bool QuarkDB::init(byte fileMode) {
  this->fileMode = fileMode;
  if (this->fileMode == QUARKDB_SPIFFS_FILE_TYPE) {
    #if defined (ESP8266)
      SPIFFS.begin();
    #elif defined(ESP32)
     if(!SPIFFS.begin(true)){
         Serial.println("SPIFFS Mount Failed");
         return false;
     }
    #endif
  }else {
    Serial.println("ERROR: File mode not supported now");
    return false;
  }
  release();
  this->cacheManager = new DBCacheManager();
  this->readProcessor = new DBReadProcessor(fileMode);
  this->writeProcessor = new DBWriteProcessor(fileMode);
  this->commandParser = new CommandParser(fileMode);
  readProcessor->setCacheManager(cacheManager);
  writeProcessor->setCacheManager(cacheManager);
  commandParser->init(readProcessor, writeProcessor, cacheManager);
  // Sync state is re-read from flash, as after a reboot
  oplog.reset();
  syncManager.init(&oplog, readProcessor, cacheManager, writeProcessor);
  syncManager.setCoreConfig(this->maxRecords, this->maxRecordSize, this->maxListCount);
  syncManager.removeCloudTaskLeftovers();
  writeProcessor->setListener(&syncManager);
  return true;
}

// Sets the max records the lists in the DB can handle based on memory of the solution
void QuarkDB::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
  readProcessor->setMaxRecords(maxRecords);
  writeProcessor->setMaxRecords(maxRecords);
  commandParser->setMaxRecords(maxRecords);
  syncManager.setCoreConfig(this->maxRecords, this->maxRecordSize, this->maxListCount);
}

// Sets the max record size each record in the list in the DB can handle based on memory of the solution
void QuarkDB::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
  readProcessor->setMaxRecordSize(maxRecordSize);
  writeProcessor->setMaxRecordSize(maxRecordSize);
  commandParser->setMaxRecordSize(maxRecordSize);
  syncManager.setCoreConfig(this->maxRecords, this->maxRecordSize, this->maxListCount);
}

// Sets the max number of lists the DB may hold: createList, createTimedList,
// importList and importAll refuse to go beyond it and exportAll bundles at
// most that many. Capped at __QUARKDB_MAX_EXPORT_LISTS__, the hard limit of
// the archive format; a smaller value keeps list enumeration and archives small.
void QuarkDB::setMaxListCount(int maxListCount) {
  DBUtils utils;
  this->maxListCount = utils.clampMaxListCount(maxListCount);
  readProcessor->setMaxListCount(this->maxListCount);
  writeProcessor->setMaxListCount(this->maxListCount);
  commandParser->setMaxListCount(this->maxListCount);
  syncManager.setCoreConfig(this->maxRecords, this->maxRecordSize, this->maxListCount);
}

// The max number of lists in effect
int QuarkDB::getMaxListCount() {
  return this->maxListCount;
}

// Creates a list in the file system. With isCompact the records are stored
// as MessagePack (ArduinoJson serializeMsgPack) instead of JSON lines.
bool QuarkDB::createList(String listName, bool isCompact) {
  return writeProcessor->createList(listName, isCompact);
}

// Creates a timestamp list in the file system. Keeps its records sorted by
// the root "_ts" key (epoch milliseconds), which every record must carry.
bool QuarkDB::createTimedList(String listName) {
  return writeProcessor->createTimedList(listName);
}

// True when the list exists and is timestamp enabled
bool QuarkDB::isTimestampList(String listName) {
  return readProcessor->isTimestampList(listName);
}
// Deletes a list in the file system
bool QuarkDB::deleteList(String listName) {
  return writeProcessor->deleteList(listName);
}
// Replaces the list with the records of a file (JSON lines, or compact when
// isCompact). The list is created in the same format as the file. The file
// is fully validated before the existing list is touched.
bool QuarkDB::importList(String listName, String filePath, bool isCompact) {
  return writeProcessor->importList(listName, filePath, isCompact) >= 0;
}
// Writes the records of a list to a file, as JSON lines or compact
bool QuarkDB::exportList(String listName, String filePath, bool isCompact) {
  return readProcessor->exportList(listName, filePath, isCompact) >= 0;
}
// Writes every list to one QuarkDB archive file
bool QuarkDB::exportAll(String filePath) {
  return readProcessor->exportAll(filePath) >= 0;
}
// Replaces every list with the contents of a QuarkDB archive file. The
// archive is fully validated before any existing list is touched.
bool QuarkDB::importAll(String filePath) {
  return writeProcessor->importAll(filePath) >= 0;
}
// Gets total record count from the list
int QuarkDB::getRecordCount(String listName) {
  return readProcessor->getRecordCount(listName);
}
// Retrieves records as a JSON Array in the result document
int QuarkDB::getRecords(String listName, String selector, JsonDocument* resultDocument) {
  return readProcessor->getRecords(listName, selector, resultDocument, maxRecords);
}
// Retrieves records as a JSON Array in the result document. Limit using maximum rows to return
int QuarkDB::getRecords(String listName, String selector, JsonDocument* resultDocument , int limitRows) {
  return readProcessor->getRecords(listName, selector, resultDocument, limitRows);
}
// Aggregates the json path `element` (e.g. "age", "person.age",
// "scores[0]") over the records matching the selector. aggregateType is
// MAX (1), MIN (2), SUM (3), AVG (4) or COUNT (5). Records where the element
// is missing, or not a number for MAX/MIN/SUM/AVG, are skipped.
// Returns the value rounded to two decimals (23.1, 4.43), -1 on error or
// when MAX/MIN/AVG have no record to aggregate. SUM and COUNT of no record
// are 0.
double QuarkDB::getAggregate(String listName, String selector, String element, int aggregateType) {
  double result = 0;
  int count = readProcessor->getAggregate(listName, selector, element, aggregateType, &result);
  if (count < 0 || !DBAggregateProcessor::hasValue(aggregateType, count)) {
    return -1;
  }
  return result;
}
// Same aggregate, also telling how many records were used: the value is
// written to *result and the number of records that contributed is
// returned, -1 on error. A return of 0 with MAX/MIN/AVG means there was
// nothing to aggregate, and a value of -1 is then a real -1.
int QuarkDB::getAggregate(String listName, String selector, String element, int aggregateType, double* result) {
  return readProcessor->getAggregate(listName, selector, element, aggregateType, result);
}
// Aggregates `aggregateElement` separately for each distinct value of
// `groupByElement`. The result document becomes {"BLR":43,"DEL":36.5}, one
// member per group, each rounded to two decimals. Returns the number of
// groups, -1 on error.
int QuarkDB::getAggregateByGroup(String listName, String selector, String aggregateElement, String groupByElement, int aggregateType, JsonDocument* resultDocument) {
  return readProcessor->getAggregateByGroup(listName, selector, aggregateElement, groupByElement, aggregateType, resultDocument);
}
// Retrieves the records of a timestamp list with startTime < "_ts" < endTime
// as a JSON Array ordered by "_ts" (ascending or descending)
int QuarkDB::getRecords(String listName, String selector, long long startTime, long long endTime, bool ascending, JsonDocument* resultDocument) {
  return readProcessor->getRecordsInRange(listName, selector, startTime, endTime, ascending, resultDocument, maxRecords);
}
// Same as above, limited to the first limitRows records of the ordered result
int QuarkDB::getRecords(String listName, String selector, long long startTime, long long endTime, bool ascending, JsonDocument* resultDocument, int limitRows) {
  return readProcessor->getRecordsInRange(listName, selector, startTime, endTime, ascending, resultDocument, limitRows);
}
// Updates records as per the matching selector
int QuarkDB::updateRecords(String listName, String selector, JsonObject document) {
  return writeProcessor->updateRecords(listName, selector,&document);
}
// Deletes records as per the matching selector
int QuarkDB::deleteRecords(String listName, String selector) {
  return writeProcessor->deleteRecords(listName, selector);
}
// Add record as to the list. On a timestamp list the record must carry a
// valid root "_ts" and replaces any stored record with the same "_ts".
bool QuarkDB::addRecord(String listName, JsonObject document) {
  return this->writeProcessor->addRecord(listName, &document);
}
// Add several records at once (best effort: invalid ones are skipped).
// Returns the number stored, -1 if the list is missing or invalid.
int QuarkDB::addRecords(String listName, JsonArray documents) {
  return this->writeProcessor->addRecords(listName, documents);
}
// Process command line interface through serial interface
void QuarkDB::processSerialCommand() {
  if (Serial.available() > 0) {
    String str = Serial.readStringUntil('\n');
    if (str.length() > 0) {
      str.trim();
      if (!str.startsWith("QUARKDB>", 0)) {
        Serial.println("ERROR:Invalid command. Add \"QUARKDB>\" at start");
      } else {
        Serial.println(this->commandParser->processCommand(str));
        if (commandParser->getMaxRecords() != maxRecords) {
          setMaxRecords(commandParser->getMaxRecords());
        }
        if (commandParser->getMaxRecordSize() != maxRecordSize) {
          setMaxRecordSize(commandParser->getMaxRecordSize());
        }
        if (commandParser->getMaxListCount() != maxListCount) {
          setMaxListCount(commandParser->getMaxListCount());
        }
      }
    } else {
      Serial.println("ERROR:Invalid command. Empty command->" + str);
    }
  }
}

// Removes all records from the list but keeps the list
// TBD: not implemented yet, always returns false
bool QuarkDB::removeRecords(String /*listName*/) {
  return false;
}

// Removes all lists from the DB
bool QuarkDB::removeAllLists() {
  return writeProcessor->deleteAllLists();
}

// Returns DB statistics
// TBD: not implemented yet, always returns nullptr
JsonDocument * QuarkDB::getDBStat() {
  return nullptr;
}

// ------------------------------------------------------- cloud backup ----

bool QuarkDB::enableSync(QuarkTransport* transport, const QuarkSyncConfig& config) {
  return syncManager.enableSync(transport, config);
}

void QuarkDB::disableSync() {
  syncManager.disableSync();
}

bool QuarkDB::isSyncEnabled() {
  return syncManager.isSyncEnabled();
}

bool QuarkDB::enableListSync(String listName, QuarkListSyncOptions options) {
  return syncManager.enableListSync(listName, options);
}

bool QuarkDB::disableListSync(String listName) {
  return syncManager.disableListSync(listName);
}

bool QuarkDB::isListSyncEnabled(String listName) {
  return syncManager.isListSyncEnabled(listName);
}

int QuarkDB::syncCloud() {
  return syncManager.syncCloud();
}

static String payloadToString(const uint8_t* payload, unsigned int length) {
  String text;
  if (payload != nullptr) {
    text.reserve(length);
    for (unsigned int i = 0; i < length; i++) {
      text += (char)payload[i];
    }
  }
  return text;
}

bool QuarkDB::isQuarkDBMessage(const char* topic, String payload) {
  return syncManager.isQuarkDBMessage(topic, payload);
}

// Convenience for PubSubClient callbacks, whose payload is not NUL terminated
bool QuarkDB::isQuarkDBMessage(const char* topic, const uint8_t* payload, unsigned int length) {
  return syncManager.isQuarkDBMessage(topic, payloadToString(payload, length));
}

bool QuarkDB::handleMessage(const char* topic, String payload) {
  return syncManager.handleMessage(topic, payload);
}

// Convenience for PubSubClient callbacks, whose payload is not NUL terminated
bool QuarkDB::handleMessage(const char* topic, const uint8_t* payload, unsigned int length) {
  return syncManager.handleMessage(topic, payloadToString(payload, length));
}

int QuarkDB::restoreFromCloud(String listName) {
  return syncManager.restoreFromCloud(listName);
}

bool QuarkDB::getSyncInfo(String listName, JsonDocument* info) {
  return syncManager.getSyncInfo(listName, info);
}

bool QuarkDB::reportStatus() {
  if (readProcessor == nullptr) {
    return false;
  }
  return syncManager.reportStatus();
}

// --------------------------------------------------------- cached lists ----

// Keeps the records of an existing list in memory so reads do not touch the
// file system. Writes still go to the file first. Call it after createList();
// the setting is persisted, so it survives a reset. Returns false if the list
// does not exist. A list that does not fit in the cache limits is still
// enabled: it is served from the file until a later read or write finds that
// it fits.
bool QuarkDB::enableCachedList(String listName) {
  if (cacheManager == nullptr) {
    return false;
  }
  return cacheManager->enableList(listName);
}

// Drops the list from memory and serves it from the file again.
// Returns false if the list was not enabled for caching.
bool QuarkDB::disableCachedList(String listName) {
  if (cacheManager == nullptr) {
    return false;
  }
  return cacheManager->disableList(listName);
}

// True if the cache of the list is enabled (persisted), whether or not the
// list is in memory right now
bool QuarkDB::isCachedListEnabled(String listName) {
  if (cacheManager == nullptr) {
    return false;
  }
  return cacheManager->isEnabled(listName);
}

// True if the records of the list are currently held in memory
bool QuarkDB::isListCached(String listName) {
  if (cacheManager == nullptr) {
    return false;
  }
  return cacheManager->isCached(listName);
}

// Maximum number of lists held in memory at the same time, clamped to
// __QUARKDB_SYSTEM_MAX_CACHED_LISTS__
void QuarkDB::setMaxCachedList(int maxCachedList) {
  if (cacheManager != nullptr) {
    cacheManager->setMaxCachedLists(maxCachedList);
  }
}

// Maximum number of record bytes held in memory across all cached lists,
// clamped to __QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__
void QuarkDB::setMaxCacheRecordsSize(int maxCachedRecordsSize) {
  if (cacheManager != nullptr) {
    cacheManager->setMaxCacheRecordsSize(maxCachedRecordsSize);
  }
}

int QuarkDB::getMaxCachedList() {
  if (cacheManager == nullptr) {
    return 0;
  }
  return cacheManager->getMaxCachedLists();
}

int QuarkDB::getMaxCacheRecordsSize() {
  if (cacheManager == nullptr) {
    return 0;
  }
  return cacheManager->getMaxCacheRecordsSize();
}

// Number of lists currently held in memory
int QuarkDB::getCachedListCount() {
  if (cacheManager == nullptr) {
    return 0;
  }
  return cacheManager->getCachedListCount();
}

// Record bytes currently held in memory across all cached lists
int QuarkDB::getCacheRecordsSize() {
  if (cacheManager == nullptr) {
    return 0;
  }
  return cacheManager->getCacheRecordsSize();
}

// Human readable status of the cache: the limits, what is in memory and,
// per list used since the reset, whether it is in memory (same text as the
// "show cache" CLI command)
String QuarkDB::getCacheStatus() {
  if (cacheManager == nullptr) {
    return "";
  }
  return cacheManager->getCacheStatus();
}

// ------------------------------------------------- cloud import/export ----

bool QuarkDB::enableCloudTasks(QuarkHttpClient* http) {
  syncManager.setHttpClient(http);
  return http != nullptr;
}

bool QuarkDB::processCloudTask() {
  if (readProcessor == nullptr) {
    return false;
  }
  return syncManager.processCloudTask();
}

bool QuarkDB::getCloudTaskInfo(JsonDocument* info) {
  return syncManager.getCloudTaskInfo(info);
}
