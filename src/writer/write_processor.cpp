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

//This is the implementation for all write operations
#include "write_processor.h"
#include "../utils/db_utils.h"
#include "../filter/filter_processor.h"
#include "../utils/format_utils.h"
#include "../utils/memory_utils.h"
#include "list_writer.h"
#include "../reader/list_reader.h"
#include <ArduinoJson.h>
#include <SPI.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif
#include <stdlib.h>

DBWriteProcessor::DBWriteProcessor(byte fileMode) {
  this->fileMode = fileMode;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  this->maxListCount = __QUARKDB_MAX_LIST_COUNT__;
  this->cacheManager = NULL;
  dbUtils = new DBUtils();
  dbFilter = new DBFilterProcessor();
  listener = NULL;
  timestampReader = new DBTimestampListReader(dbUtils, dbFilter);
  timestampWriter = new DBTimestampListWriter(dbUtils, dbFilter, timestampReader);
}

DBWriteProcessor::~DBWriteProcessor() {
  delete timestampWriter;
  delete timestampReader;
  delete dbFilter;
  delete dbUtils;
}

// The memory copy of cached lists is kept in step with every write. Not owned.
void DBWriteProcessor::setCacheManager(DBCacheManager* cacheManager) {
  this->cacheManager = cacheManager;
}

// Observer notified after every successful write
void DBWriteProcessor::setListener(DBWriteListener* listener) {
  this->listener = listener;
}

// True (with an error) when creating listName would exceed the max list count
bool DBWriteProcessor::listLimitReached(String listName) {
  int count = dbUtils->listCount();
  if (count < 0 || count < maxListCount) {
    return false;
  }
  Serial.println("ERROR:List limit of " + String(maxListCount) + " reached, see setMaxListCount ->" + listName);
  return true;
}

// Checks the list name, recovers an interrupted rewrite, and verifies that
// the list file exists.
bool DBWriteProcessor::prepareListWrite(String* listName) {
  listName->trim();
  if (!dbUtils->validateListName(listName->c_str())) {
    Serial.println("ERROR:List Name Invalid ->" + *listName);
    return false;
  }
  dbUtils->recoverList(*listName);
  if (!SPIFFS.exists(dbUtils->getListFileName(*listName))) {
    Serial.println("ERROR:List does not exist ->" + *listName);
    return false;
  }
  return true;
}

int DBWriteProcessor::countJsonRecords(String listName) {
  DBListReader reader;
  if (!reader.open(dbUtils->getListFileName(listName), maxRecordSize)) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  int count = 0;
  JsonDocument record;
  int status;
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_OK) {
      count++;
    }
  }
  bool oom = reader.outOfMemory();
  reader.close();
  return oom ? -1 : count;
}

// Create a list in the filesystem. A compact list stores its records as
// MessagePack frames behind a header (see utils/format_utils.h); a JSON
// list (the default) is an empty file that grows one JSON line per record.
bool DBWriteProcessor::createList(String listName, bool isCompact) {
  return createListInternal(listName, isCompact, false);
}

// Create a timestamp-enabled list in the filesystem. Records are kept sorted
// by root "_ts" and accompanied by a ".ts" marker/state file.
bool DBWriteProcessor::createTimedList(String listName) {
  return createListInternal(listName, false, true);
}

bool DBWriteProcessor::createListInternal(String listName, bool isCompact, bool isTimestamp) {
  listName.trim();
  if(!dbUtils->validateListName(listName.c_str())) {
    return false;
  }
  dbUtils->recoverList(listName);
  String fileName = dbUtils->getListFileName(listName);
  if(SPIFFS.exists(fileName)) {
    Serial.println("ERROR:List already exists ->" + listName );
    return false;
  }
  if (listLimitReached(listName)) {
    return false;
  }
  // A marker without a list is left over from a create or delete that lost
  // power halfway. It must not make this new list timestamp enabled.
  String markerFileName = dbUtils->getTimestampMarkerFileName(listName);
  if (SPIFFS.exists(markerFileName) && !SPIFFS.remove(markerFileName)) {
    return false;
  }
  // The marker goes first: if power is lost before the data file exists the
  // list does not exist yet and the stale marker is cleaned up above.
  if (isTimestamp && !dbUtils->writeTimestampState(listName, 0, QUARKDB_TS_OPEN_START, 0)) {
    SPIFFS.remove(markerFileName);
    return false;
  }
  DBListWriter writer;
  if (!writer.open(fileName, isCompact, false)) {
    Serial.println("Error opening file for writing");
    SPIFFS.remove(fileName);
    if (isTimestamp) {
      SPIFFS.remove(markerFileName);
    }
    return false;
  }
  if (!writer.close()) {
    Serial.println("Error writing file ->" + fileName);
    SPIFFS.remove(fileName);
    if (isTimestamp) {
      SPIFFS.remove(markerFileName);
    }
    return false;
  }
  // A new list starts without cache; enableCachedList() turns it on
  if (cacheManager != NULL) {
    cacheManager->removeList(listName);
  }
  if (listener != NULL) {
    listener->onListCreated(listName);
  }
  return true;
}

// Remove a list in the filesystem
bool DBWriteProcessor::deleteList(String listName) {
  listName.trim();
  if(!dbUtils->validateListName(listName.c_str())) {
    return false;
  }
  dbUtils->recoverList(listName);
  String fileName = dbUtils->getListFileName(listName);
  if(!SPIFFS.exists(fileName)) {
    Serial.println("ERROR:List does not exist ->" + listName );
    return false;
  }
  // Remove leftover rewrite files first so a ".new" file can never bring
  // the list back if power is lost before the list file is removed
  String tempFileName = dbUtils->getTempFileName(listName);
  if(SPIFFS.exists(tempFileName)) {
    SPIFFS.remove(tempFileName);
  }
  String newFileName = dbUtils->getNewFileName(listName);
  if(SPIFFS.exists(newFileName) && !SPIFFS.remove(newFileName)) {
    return false;
  }
  // The memory copy cannot be trusted once the remove starts (the file may
  // end up half erased); it is forgotten for good once the list is gone
  if (cacheManager != NULL) {
    cacheManager->invalidate(listName);
  }
  if (!SPIFFS.remove(fileName)) {
    return false;
  }
  if (cacheManager != NULL) {
    cacheManager->removeList(listName);
  }
  // The marker goes last; a stale one is cleaned up by the next createList()
  String markerFileName = dbUtils->getTimestampMarkerFileName(listName);
  if (SPIFFS.exists(markerFileName)) {
    SPIFFS.remove(markerFileName);
  }
  if (listener != NULL) {
    listener->onListDeleted(listName);
  }
  return true;
}

// Remove every list in the filesystem. Returns false if any could not be
// removed; the others are still removed.
bool DBWriteProcessor::deleteAllLists() {
  std::vector<String> names;
  if (!dbUtils->listNames(&names)) {
    return false;
  }
  bool allRemoved = true;
  for (size_t i = 0; i < names.size(); i++) {
    if (!deleteList(names[i])) {
      allRemoved = false;
    }
  }
  return allRemoved;
}

// Update records in the list: every record matching the selector is
// replaced by the document (see DBTimestampListWriter::updateRecords for
// the timestamp list rules). Returns the number of matches, -1 on failure.
int DBWriteProcessor::updateRecords(String listName , String selector,JsonObject* jsonObject) {
  JsonDocument filterDoc;
  if (deserializeJson(filterDoc, selector)) {
    Serial.println("ERROR: Invalid selector or size more than 500 bytes->" + selector);
    return -1;
  }
  if (!prepareListWrite(&listName)) {
    return -1;
  }
  JsonDocument holder;
  JsonObject fields = DBRowIds::userFields(*jsonObject, &holder);
  String updateObjectJson;
  serializeJson(fields, updateObjectJson);
  DBRowIds ids(listener, listName, maxRecordSize);
  int count = dbUtils->isTimestampList(listName)
                  ? timestampWriter->updateRecords(listName, &filterDoc, &fields, &ids)
                  : this->updateFromJson(listName, &filterDoc, updateObjectJson, &ids);
  if (count > 0 && listener != NULL) {
    // Canonical single-line selector for the oplog
    String selectorJson;
    serializeJson(filterDoc, selectorJson);
    listener->onRecordsUpdated(listName, ids.selector(), selectorJson, updateObjectJson, count);
  }
  return count;
}

// Delete records in the list. Returns the number of matches, -1 on failure.
int DBWriteProcessor::deleteRecords(String listName, String selector) {
  JsonDocument filterDoc;
  if (deserializeJson(filterDoc, selector)) {
    Serial.println("ERROR: Invalid filter->" + selector);
    return -1;
  }
  if (!prepareListWrite(&listName)) {
    return -1;
  }
  DBRowIds ids(listener, listName, maxRecordSize);
  int count = dbUtils->isTimestampList(listName)
                  ? timestampWriter->deleteRecords(listName, &filterDoc, &ids)
                  : this->deleteFromJson(listName, &filterDoc, &ids);
  if (count > 0 && listener != NULL) {
    String selectorJson;
    serializeJson(filterDoc, selectorJson);
    listener->onRecordsDeleted(listName, ids.selector(), selectorJson, count);
  }
  return count;
}
// Update records in the list
int DBWriteProcessor::updateFromJson(String listName, JsonDocument* filterDoc, String updateObjectJson, DBRowIds* ids) {
  return this->rewriteList(listName, filterDoc, &updateObjectJson, ids);
}
// Delete records in the list
int DBWriteProcessor::deleteFromJson(String listName, JsonDocument* filterDoc, DBRowIds* ids) {
  return this->rewriteList(listName, filterDoc, NULL, ids);
}

// Rewrite the list with matching records replaced by updateObjectJson, or
// removed when updateObjectJson is NULL. Returns the number of matches.
// With filterDoc NULL nothing matches and the list is rewritten as is,
// which drops incomplete records (used to repair a torn compact list).
// The new contents go to a ".tmp" file, renamed to ".new" once fully written
// and then installed as the list, so a power loss never leaves the list
// truncated (see DBUtils::recoverList). The rewrite keeps the list's format.
// ids collects the row ids of the matches (NULL for a repair).
int DBWriteProcessor::rewriteList(String listName, JsonDocument* filterDoc, const String* updateObjectJson, DBRowIds* ids) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return -1;
  }
  dbUtils->recoverList(listName);
  String fileName = dbUtils->getListFileName(listName);
  String tempFileName = dbUtils->getTempFileName(listName);
  if (!SPIFFS.exists(fileName)) {
    return -1;
  }
  DBListReader reader;
  if (!reader.open(fileName, maxRecordSize)) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  bool compact = reader.isCompact();
  bool repair = filterDoc == NULL;
  // A cached list gets the records written to the new file staged in memory
  // and swaps them in once the new file is installed
  bool cached = !compact && !repair && cacheManager != NULL && cacheManager->ensureLoaded(listName);
  DBListWriter writer;
  if (!writer.open(tempFileName, compact, false)) {
    Serial.println("Error opening file for writing");
    reader.close();
    SPIFFS.remove(tempFileName);
    return -1;
  }
  if (cached) {
    cacheManager->beginRewrite(listName);
  }
  JsonObject root;
  if (!repair) {
    root = filterDoc->as<JsonObject>();
  }
  int matchCount = 0;
  bool writeOk = true;
  JsonDocument record;
  String jsonString;
  int status;
  while (writeOk && (status = reader.next(&record, &jsonString)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP) {
      continue;
    }
    bool mismatch = repair || dbFilter->filterParse(root, record, false);
    long id = repair ? 0 : DBRowIds::idOf(record.as<JsonVariantConst>());
    if (!mismatch) {
      matchCount++;
      ids->matched(id);
      if (updateObjectJson == NULL) {
        continue;
      }
      Serial.println(" updating object" + String(matchCount));
      String updated = ids->replacement(*updateObjectJson, id);
      writeOk = writer.writeJsonLine(updated);
      if (writeOk && cached) {
        cacheManager->stageRecord(listName, updated);
      }
    } else if (!repair && id == 0 && ids->active()) {
      // Numbered now, so that later changes can name it to the cloud
      if (compact) {
        jsonString = "";
        serializeJson(record, jsonString);
      }
      String numbered = ids->untouched(jsonString, id);
      writeOk = writer.writeJsonLine(numbered);
      if (writeOk && cached) {
        cacheManager->stageRecord(listName, numbered);
      }
    } else if (compact) {
      writeOk = writer.writeRecord(record.as<JsonVariantConst>());
    } else {
      writeOk = writer.writeJsonLine(jsonString);
      if (writeOk && cached) {
        cacheManager->stageRecord(listName, jsonString);
      }
    }
  }
  if (reader.outOfMemory()) {
    writeOk = false;
  }
  // A record too large for the max record size cannot be carried over, so
  // the rewrite is refused rather than dropping it
  if (reader.skippedOversized()) {
    Serial.println("ERROR:List has a record larger than max record size, raise it with setMaxRecordSize ->" + listName);
    writeOk = false;
  }
  reader.close();
  if (!writer.close()) {
    writeOk = false;
  }
  if (!writeOk) {
    Serial.println("Error writing file ->" + tempFileName);
    SPIFFS.remove(tempFileName);
    if (cached) cacheManager->abortRewrite(listName);
    return -1;
  }
  // Nothing changed, so skip the flash write
  if (matchCount == 0 && !repair) {
    SPIFFS.remove(tempFileName);
    if (cached) cacheManager->abortRewrite(listName);
    return 0;
  }
  if (!repair) {
    ids->commit();
  }
  // Marks the rewrite complete: from here a power loss rolls forward
  if (!SPIFFS.rename(tempFileName, dbUtils->getNewFileName(listName))) {
    Serial.println("Error writing file ->" + tempFileName);
    SPIFFS.remove(tempFileName);
    if (cached) cacheManager->abortRewrite(listName);
    return -1;
  }
  if (!dbUtils->installNewFile(listName)) {
    // The ".new" file is kept so recoverList() can install it later. The
    // memory copy is dropped as it no longer matches what the next access
    // will install.
    Serial.println("Error replacing list ->" + listName);
    if (cached) {
      cacheManager->abortRewrite(listName);
      cacheManager->invalidate(listName);
    }
    return -1;
  }
  if (cached) cacheManager->commitRewrite(listName);
  return matchCount;
}

// Rewrites a compact list whose last frame is incomplete (power loss during
// an append), keeping every complete record
bool DBWriteProcessor::repairList(String listName) {
  Serial.println("Repairing incomplete record in ->" + listName);
  return rewriteList(listName, NULL, NULL, NULL) >= 0;
}

// Add record in the list
bool DBWriteProcessor::addRecord(String listName, JsonObject* jsonObject) {
  if (!prepareListWrite(&listName)) {
    return false;
  }
  JsonDocument holder;
  JsonObject fields = DBRowIds::userFields(*jsonObject, &holder);
  if (dbUtils->isTimestampList(listName)) {
    DBRecordLine record;
    if (!timestampWriter->prepareRecord(listName, fields, &record)) {
      return false;
    }
    return timestampWriter->addRecords(listName, &record, 1, listener, maxRecordSize) == 1;
  }
  DBRowIds ids(listener, listName, maxRecordSize);
  JsonDocument rows;
  JsonObject row = ids.newRecord(fields, &rows);
  if (row.isNull() && !fields.isNull()) {
    return false;
  }
  String fileName = dbUtils->getListFileName(listName);
  String jsonString;
  serializeJson(row, jsonString);
  // A power loss during an earlier append can leave a partial last record.
  // JSON list: a last line with no newline; terminate it so this record
  // starts on its own line. Compact list: an incomplete last frame; the list
  // is rewritten without it so frames stay aligned.
  bool compact = false;
  bool needsNewline = false;
  bool torn = false;
  File file = SPIFFS.open(fileName, "r");
  if (file) {
    compact = DBFormatUtils::readMagic(file, QUARKDB_COMPACT_MAGIC);
    if (compact) {
      // Checking the last frame needs one record buffer
      size_t bufferSize = DBMemoryUtils::recordBufferSize(file.size(), maxRecordSize);
      uint8_t* buffer = bufferSize > 0 ? (uint8_t*)malloc(bufferSize) : NULL;
      torn = !DBFormatUtils::lastFrameIntact(file, buffer, buffer != NULL ? bufferSize : 0);
      free(buffer);
    } else {
      size_t fileSize = file.size();
      if (fileSize > 0 && file.seek(fileSize - 1)) {
        needsNewline = file.read() != '\n';
      }
    }
    file.close();
  }
  if (compact) {
    // A compact record must stay readable with the planned buffer size
    size_t recordSize = measureMsgPack(row);
    if (maxRecordSize > 0 && recordSize > (size_t)maxRecordSize) {
      Serial.println("ERROR:Record of " + String((unsigned long)recordSize) + " bytes is larger than max record size "
                     + String(maxRecordSize) + " ->" + listName);
      return false;
    }
  } else {
    int existing = countJsonRecords(listName);
    if (existing < 0) {
      return false;
    }
    if (existing >= maxRecords) {
      Serial.println("ERROR:List full, max records " + String(maxRecords) + " ->" + listName + ", skipping 1");
      return false;
    }
  }
  if (torn && !repairList(listName)) {
    return false;
  }
  ids.commit();
  // Load the list into memory before the append so the new record is not
  // counted twice; it is added to the memory copy once it is on file
  bool cached = !compact && cacheManager != NULL && cacheManager->ensureLoaded(listName);
  DBListWriter writer;
  if (!writer.open(fileName, compact, true)) {
    Serial.println("Error opening file for writing");
    return false;
  }
  if (needsNewline) {
    writer.writeNewline();
  }
  if (compact) {
    writer.writeRecord(row);
  } else {
    writer.writeJsonLine(jsonString);
  }
  Serial.println("writing record " + jsonString);
  bool writeOk = writer.close();
  if (writeOk && listener != NULL) {
    listener->onRecordAdded(listName, jsonString);
  }
  if (cached) {
    if (writeOk) {
      cacheManager->recordAdded(listName, jsonString, row);
    } else {
      // The file may hold a partial line; reload from it on the next access
      cacheManager->invalidate(listName);
    }
  }
  return writeOk;
}

// Add several records in one go, best effort: elements that are not valid
// records of the list are skipped and the rest are stored as far as
// maxRecords allows (see DBTimestampListWriter::addRecords for how a
// timestamp batch is cut). Returns the number stored, -1 when the list
// cannot be written to.
int DBWriteProcessor::addRecords(String listName, JsonArray documents) {
  if (!prepareListWrite(&listName)) {
    return -1;
  }
  int total = (int)documents.size();
  if (total == 0) {
    return 0;
  }
  if (dbUtils->isTimestampList(listName)) {
    DBRecordLine* records = new DBRecordLine[total];
    int count = 0;
    for (JsonVariant document : documents) {
      if (!document.is<JsonObject>()) {
        Serial.println("ERROR:Skipping element that is not an object ->" + listName);
        continue;
      }
      JsonDocument holder;
      if (timestampWriter->prepareRecord(listName, DBRowIds::userFields(document.as<JsonObject>(), &holder), &records[count])) {
        count++;
      }
    }
    int stored = timestampWriter->addRecords(listName, records, count, listener, maxRecordSize);
    delete[] records;
    return stored;
  }
  String fileName = dbUtils->getListFileName(listName);
  bool compact = false;
  bool needsNewline = false;
  bool torn = false;
  File file = SPIFFS.open(fileName, "r");
  if (file) {
    compact = DBFormatUtils::readMagic(file, QUARKDB_COMPACT_MAGIC);
    if (compact) {
      size_t bufferSize = DBMemoryUtils::recordBufferSize(file.size(), maxRecordSize);
      uint8_t* buffer = bufferSize > 0 ? (uint8_t*)malloc(bufferSize) : NULL;
      torn = !DBFormatUtils::lastFrameIntact(file, buffer, buffer != NULL ? bufferSize : 0);
      free(buffer);
    } else {
      size_t fileSize = file.size();
      if (fileSize > 0 && file.seek(fileSize - 1)) {
        needsNewline = file.read() != '\n';
      }
    }
    file.close();
  }
  int remaining = 0;
  if (!compact) {
    int existing = countJsonRecords(listName);
    if (existing < 0) {
      return -1;
    }
    remaining = maxRecords - existing;
    if (remaining < 0) {
      remaining = 0;
    }
  }
  DBRowIds ids(listener, listName, maxRecordSize);
  JsonDocument rows;  // the numbered records
  std::vector<JsonObject> admittedObjects;
  std::vector<String> admittedJsons;
  int skippedForCapacity = 0;
  for (JsonVariant document : documents) {
    if (!document.is<JsonObject>()) {
      Serial.println("ERROR:Skipping element that is not an object ->" + listName);
      continue;
    }
    JsonObject obj = document.as<JsonObject>();
    if (!obj[__QUARKDB_ROW_ID_KEY__].isUnbound()) {
      Serial.println("WARN:Field \"" __QUARKDB_ROW_ID_KEY__ "\" is reserved and was ignored");
      obj.remove(__QUARKDB_ROW_ID_KEY__);
    }
    if (compact) {
      size_t recordSize = measureMsgPack(obj);
      if (maxRecordSize > 0 && recordSize > (size_t)maxRecordSize) {
        Serial.println("ERROR:Record of " + String((unsigned long)recordSize) + " bytes is larger than max record size "
                       + String(maxRecordSize) + " ->" + listName);
        continue;
      }
    } else if ((int)admittedJsons.size() >= remaining) {
      skippedForCapacity++;
      continue;
    }
    obj = ids.newRecord(obj, &rows);
    if (obj.isNull()) {
      return -1;
    }
    String json;
    serializeJson(obj, json);
    admittedObjects.push_back(obj);
    admittedJsons.push_back(json);
  }
  if (skippedForCapacity > 0) {
    Serial.println("ERROR:List full, max records " + String(maxRecords) + " ->" + listName + ", skipping " + String(skippedForCapacity));
  }
  if (admittedJsons.empty()) {
    return 0;
  }
  if (torn && !repairList(listName)) {
    return -1;
  }
  ids.commit();
  // Load before appending so the batch is not counted twice
  bool cached = !compact && cacheManager != NULL && cacheManager->ensureLoaded(listName);
  DBListWriter writer;
  if (!writer.open(fileName, compact, true)) {
    Serial.println("Error opening file for writing");
    return -1;
  }
  if (needsNewline) {
    writer.writeNewline();
  }
  int written = 0;
  for (size_t i = 0; i < admittedJsons.size(); i++) {
    bool ok = compact ? writer.writeRecord(admittedObjects[i]) : writer.writeJsonLine(admittedJsons[i]);
    if (!ok) {
      break;
    }
    Serial.println("writing record " + admittedJsons[i]);
    written++;
  }
  if (!writer.close()) {
    if (cached) {
      cacheManager->invalidate(listName);
    }
    return 0;
  }
  if (cached) {
    for (int i = 0; i < written; i++) {
      cacheManager->recordAdded(listName, admittedJsons[i], admittedObjects[i]);
    }
  }
  if (listener != NULL) {
    for (int i = 0; i < written; i++) {
      listener->onRecordAdded(listName, admittedJsons[i]);
    }
  }
  return written;
}

// ---- importList ----

// Loads a whole file into memory, after checking that the heap can hold it
// (see utils/memory_utils.h). *data receives the block (free() it; NULL for
// an empty file) and *size its length. Returns false on error.
bool DBWriteProcessor::loadFile(String path, uint8_t** data, size_t* size) {
  *data = NULL;
  *size = 0;
  File in = SPIFFS.open(path, "r");
  if (!in) {
    Serial.println("Error opening file for reading ->" + path);
    return false;
  }
  size_t fileSize = in.size();
  if (!DBMemoryUtils::hasHeapFor(fileSize, maxRecordSize, path)) {
    in.close();
    return false;
  }
  if (fileSize == 0) {
    in.close();
    return true;
  }
  uint8_t* block = (uint8_t*)malloc(fileSize);
  if (block == NULL) {
    in.close();
    return false;
  }
  bool loaded = DBFormatUtils::readBytes(in, block, fileSize, NULL);
  in.close();
  if (!loaded) {
    Serial.println("Error reading file ->" + path);
    free(block);
    return false;
  }
  *data = block;
  *size = fileSize;
  return true;
}

// Loads a list file of the given format and writes its records to
// tempFileName, strictly: every record must parse, be a JSON object and be
// no larger than the max record size, and a compact file must end on a
// complete frame. Returns the record count, or -1 (tempFileName removed).
int DBWriteProcessor::stageListFromFile(String path, bool isCompact, String tempFileName) {
  uint8_t* data = NULL;
  size_t fileSize = 0;
  if (!loadFile(path, &data, &fileSize)) {
    return -1;
  }
  DBChunkReader reader(data, fileSize, maxRecordSize, false);
  if (reader.isCompact() != isCompact) {
    if (isCompact) {
      Serial.println("ERROR:Not a QuarkDB compact file ->" + path);
    } else {
      Serial.println("ERROR:File is compact, import it with isCompact=true ->" + path);
    }
    free(data);
    return -1;
  }
  DBListWriter writer;
  if (!writer.open(tempFileName, isCompact, false)) {
    Serial.println("Error opening file for writing");
    free(data);
    SPIFFS.remove(tempFileName);
    return -1;
  }
  int count = 0;
  bool ok = true;
  JsonDocument record;
  int status;
  while (ok && (status = reader.next(&record)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP || !record.is<JsonObject>()) {
      if (reader.skippedOversized()) {
        Serial.println("ERROR:Record " + String(count + 1) + " is larger than max record size " + String(maxRecordSize) + " in ->" + path);
      } else {
        Serial.println("ERROR:Invalid record " + String(count + 1) + " in ->" + path);
      }
      ok = false;
      break;
    }
    record.remove(__QUARKDB_ROW_ID_KEY__);  // ids belong to the list, not to its content
    ok = writer.writeRecord(record.as<JsonVariantConst>());
    count++;
  }
  if (ok && reader.truncated()) {
    Serial.println("ERROR:Incomplete record " + String(count + 1) + " in ->" + path);
    ok = false;
  }
  free(data);
  if (!writer.close()) {
    Serial.println("Error writing file ->" + tempFileName);
    ok = false;
  }
  if (!ok) {
    SPIFFS.remove(tempFileName);
    return -1;
  }
  return count;
}

// Installs a fully written ".tmp" file as the list: rename to ".new" so a
// power loss rolls forward, then replace the list file
bool DBWriteProcessor::installStagedList(String listName) {
  String tempFileName = dbUtils->getTempFileName(listName);
  if (!SPIFFS.rename(tempFileName, dbUtils->getNewFileName(listName))) {
    Serial.println("Error writing file ->" + tempFileName);
    SPIFFS.remove(tempFileName);
    return false;
  }
  if (!dbUtils->installNewFile(listName)) {
    // The ".new" file is kept so recoverList() can install it later
    Serial.println("Error replacing list ->" + listName);
    return false;
  }
  return true;
}

// Imports a file as a list, replacing a list of the same name. The file is
// read completely into a ".tmp" file first and the existing list is only
// replaced once every record has been validated and written, so a bad file
// or a failed write leaves the existing list untouched.
// Returns the number of records imported, or -1 on error.
int DBWriteProcessor::importList(String listName, String filePath, bool isCompact) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    Serial.println("ERROR:List Name Invalid ->" + listName);
    return -1;
  }
  String path = dbUtils->normalizeFilePath(filePath);
  if (path == "") {
    Serial.println("ERROR:Invalid file path ->" + filePath);
    return -1;
  }
  if (!SPIFFS.exists(path)) {
    Serial.println("ERROR:File not found ->" + path);
    return -1;
  }
  dbUtils->recoverList(listName);
  if (!SPIFFS.exists(dbUtils->getListFileName(listName)) && listLimitReached(listName)) {
    return -1;
  }
  int count = stageListFromFile(path, isCompact, dbUtils->getTempFileName(listName));
  if (count < 0) {
    return -1;
  }
  if (cacheManager != NULL) {
    cacheManager->invalidate(listName);
  }
  if (!installStagedList(listName)) {
    return -1;
  }
  if (cacheManager != NULL) {
    cacheManager->removeList(listName);
  }
  String markerFileName = dbUtils->getTimestampMarkerFileName(listName);
  if (SPIFFS.exists(markerFileName)) {
    SPIFFS.remove(markerFileName);
  }
  if (listener != NULL) {
    listener->onListReplaced(listName);
  }
  return count;
}

// True when the subset is NULL (every list) or names the list
static bool inSubset(const std::vector<String>* only, const String& listName) {
  if (only == NULL) {
    return true;
  }
  for (size_t i = 0; i < only->size(); i++) {
    if ((*only)[i] == listName) {
      return true;
    }
  }
  return false;
}

// ---- importAll ----
// The archive format is in utils/format_utils.h. Phase 1 reads and checks
// the table of contents and plans the memory for the largest list section.
// Phase 2 loads one list section at a time into that block and writes it to
// the list's ".tmp" file, then checks the trailer; any problem discards the
// ".tmp" files and leaves the database exactly as it was. Phase 3 renames
// the ".tmp" files to ".new", removes the lists that are not in the archive
// and installs the ".new" files; from here a power loss is rolled forward
// list by list by DBUtils::recoverList(). The table is re-read from the
// file whenever a phase needs it, so memory does not grow with the number
// of lists.

// Phase 1: the table of contents. Every entry is checked (name, contiguous
// byte ranges, room for the trailer) and every list named in it, as well as
// every existing list, is recovered so no stale ".tmp"/".new" is around.
bool DBWriteProcessor::readArchiveTable(File* in, String path, bool subset, uint32_t* hash, size_t* listCount, uint32_t* totalRecords, size_t* largestSection) {
  size_t fileSize = in->size();
  uint8_t countBytes[2];
  if (!DBFormatUtils::readBytes(*in, countBytes, 2, hash)) {
    Serial.println("ERROR:Export file is incomplete ->" + path);
    return false;
  }
  *listCount = (size_t)countBytes[0] | ((size_t)countBytes[1] << 8);
  // A full import replaces every list with the archive's; a subset only
  // adds or replaces the lists it names (checked by importLists())
  int allowed = subset ? __QUARKDB_MAX_EXPORT_LISTS__ : maxListCount;
  if ((int)*listCount > allowed) {
    Serial.println("ERROR:Export file has too many lists, at most " + String(allowed) + " (see setMaxListCount) ->" + path);
    return false;
  }
  std::vector<String> existing;
  if (dbUtils->listNames(&existing)) {
    for (size_t i = 0; i < existing.size(); i++) {
      dbUtils->recoverList(existing[i]);
    }
  }
  uint32_t expectedStart = DBFormatUtils::archiveSectionsOffset(*listCount);
  *totalRecords = 0;
  *largestSection = 0;
  for (size_t i = 0; i < *listCount; i++) {
    DBArchiveEntry entry;
    if (!DBFormatUtils::readArchiveEntry(*in, &entry, hash)) {
      Serial.println("ERROR:Invalid list entry in ->" + path);
      return false;
    }
    if (!dbUtils->validateListName(entry.name.c_str())) {
      Serial.println("ERROR:Invalid list name in export file ->" + entry.name);
      return false;
    }
    if (entry.start != expectedStart || entry.end < entry.start
        || (size_t)entry.end + QUARKDB_ARCHIVE_TRAILER_LEN > fileSize) {
      Serial.println("ERROR:Invalid byte range for list in export file ->" + entry.name);
      return false;
    }
    expectedStart = entry.end;
    *totalRecords += entry.recordCount;
    if (entry.end - entry.start > *largestSection) {
      *largestSection = entry.end - entry.start;
    }
    dbUtils->recoverList(entry.name);
  }
  if ((size_t)expectedStart + QUARKDB_ARCHIVE_TRAILER_LEN != fileSize) {
    Serial.println("ERROR:Export file is incomplete ->" + path);
    return false;
  }
  return true;
}

// Phase 2 for one list: load its section, check every record and write the
// list's ".tmp" file
bool DBWriteProcessor::stageArchiveSection(File* in, String path, DBArchiveEntry* entry, bool stage, uint8_t* section, uint32_t* hash, uint32_t* recordCount) {
  if (!stage) {
    // A list outside the subset: its bytes still count for the checksum
    // that guards the whole archive, but nothing is written
    if (!in->seek(entry->start) || !DBFormatUtils::readBytes(*in, section, entry->end - entry->start, hash)) {
      Serial.println("ERROR:Export file is incomplete ->" + path);
      return false;
    }
    *recordCount += entry->recordCount;
    return true;
  }
  String tempFileName = dbUtils->getTempFileName(entry->name);
  // Phase 1 removed every stale ".tmp", so one here is from this import
  if (SPIFFS.exists(tempFileName)) {
    Serial.println("ERROR:Duplicate list name in export file ->" + entry->name);
    return false;
  }
  size_t sectionSize = entry->end - entry->start;
  if (!in->seek(entry->start) || !DBFormatUtils::readBytes(*in, section, sectionSize, hash)) {
    Serial.println("ERROR:Export file is incomplete ->" + path);
    return false;
  }
  DBListWriter writer;
  if (!writer.open(tempFileName, entry->compact, false)) {
    Serial.println("Error opening file for writing ->" + entry->name);
    return false;
  }
  DBChunkReader reader(section, sectionSize, maxRecordSize, true);
  uint32_t listRecords = 0;
  bool ok = true;
  JsonDocument record;
  int status;
  while ((status = reader.next(&record)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP || !record.is<JsonObject>()) {
      if (reader.skippedOversized()) {
        Serial.println("ERROR:Record " + String((unsigned long)listRecords + 1) + " of list " + entry->name
                       + " is larger than max record size, raise it with setMaxRecordSize ->" + path);
      } else {
        Serial.println("ERROR:Invalid record " + String((unsigned long)listRecords + 1) + " of list " + entry->name + " in ->" + path);
      }
      ok = false;
      break;
    }
    record.remove(__QUARKDB_ROW_ID_KEY__);
    if (!writer.writeRecord(record.as<JsonVariantConst>())) {
      Serial.println("Error writing file ->" + entry->name);
      ok = false;
      break;
    }
    listRecords++;
  }
  if (ok && (reader.truncated() || listRecords != entry->recordCount)) {
    Serial.println("ERROR:Incomplete records for list " + entry->name + " in ->" + path);
    ok = false;
  }
  if (!writer.close()) {
    ok = false;
  }
  *recordCount += listRecords;
  return ok;
}

// Phase 2: every list, one section at a time through the same block
bool DBWriteProcessor::stageArchiveSections(File* in, String path, size_t listCount, const std::vector<String>* only, uint8_t* section, uint32_t* hash, uint32_t* recordCount) {
  for (size_t i = 0; i < listCount; i++) {
    DBArchiveEntry entry;
    if (!DBFormatUtils::readArchiveEntryAt(*in, i, &entry)) {
      return false;
    }
    if (!stageArchiveSection(in, path, &entry, inSubset(only, entry.name), section, hash, recordCount)) {
      return false;
    }
  }
  return true;
}

// The trailer: end marker, record count and checksum must all match
bool DBWriteProcessor::verifyArchiveTrailer(File* in, String path, uint32_t hash, uint32_t recordCount, uint32_t totalRecords) {
  uint8_t trailer[QUARKDB_ARCHIVE_TRAILER_LEN];
  if (!in->seek(in->size() - QUARKDB_ARCHIVE_TRAILER_LEN)
      || !DBFormatUtils::readBytes(*in, trailer, 5, &hash) || !DBFormatUtils::readBytes(*in, trailer + 5, 4, NULL)) {
    Serial.println("ERROR:Export file is incomplete ->" + path);
    return false;
  }
  if (trailer[0] != QUARKDB_ARCHIVE_END || DBFormatUtils::readU32(trailer + 1) != recordCount
      || recordCount != totalRecords || DBFormatUtils::readU32(trailer + 5) != hash) {
    Serial.println("ERROR:Export file checksum mismatch ->" + path);
    return false;
  }
  return true;
}

// Removes whatever phase 2 or 3 left for the lists of the archive
void DBWriteProcessor::discardArchiveLists(File* in, size_t listCount, const std::vector<String>* only) {
  for (size_t i = 0; i < listCount; i++) {
    DBArchiveEntry entry;
    if (DBFormatUtils::readArchiveEntryAt(*in, i, &entry) && inSubset(only, entry.name)) {
      SPIFFS.remove(dbUtils->getTempFileName(entry.name));
      SPIFFS.remove(dbUtils->getNewFileName(entry.name));
    }
  }
}

// Phase 3: mark every staged list complete (".tmp" -> ".new"), remove the
// lists that are not in the archive (full import only), then install the
// ".new" files
bool DBWriteProcessor::commitArchiveLists(File* in, size_t listCount, const std::vector<String>* only) {
  for (size_t i = 0; i < listCount; i++) {
    DBArchiveEntry entry;
    if (!DBFormatUtils::readArchiveEntryAt(*in, i, &entry)) {
      Serial.println("Error reading export file table");
      discardArchiveLists(in, listCount, only);
      return false;
    }
    if (!inSubset(only, entry.name)) {
      continue;
    }
    if (!SPIFFS.rename(dbUtils->getTempFileName(entry.name), dbUtils->getNewFileName(entry.name))) {
      Serial.println("Error writing file ->" + entry.name);
      discardArchiveLists(in, listCount, only);
      return false;
    }
  }
  bool installed = true;
  if (only == NULL) {
    // Phase 1 recovered every list, so a ".new" now marks exactly the lists
    // of the archive; every other list goes
    std::vector<String> existing;
    if (dbUtils->listNames(&existing)) {
      for (size_t i = 0; i < existing.size(); i++) {
        if (!SPIFFS.exists(dbUtils->getNewFileName(existing[i])) && !deleteList(existing[i])) {
          installed = false;
        }
      }
    } else {
      installed = false;
    }
  }
  for (size_t i = 0; i < listCount; i++) {
    DBArchiveEntry entry;
    if (!DBFormatUtils::readArchiveEntryAt(*in, i, &entry)) {
      installed = false;
      continue;
    }
    if (!inSubset(only, entry.name)) {
      continue;
    }
    if (!dbUtils->installNewFile(entry.name)) {
      // The ".new" file is kept so recoverList() can install it later
      Serial.println("Error replacing list ->" + entry.name);
      if (cacheManager != NULL) {
        cacheManager->invalidate(entry.name);
      }
      installed = false;
      continue;
    }
    if (cacheManager != NULL) {
      cacheManager->removeList(entry.name);
    }
    String markerFileName = dbUtils->getTimestampMarkerFileName(entry.name);
    if (entry.timestamp) {
      if (!dbUtils->clearTimestampState(entry.name)) {
        installed = false;
      }
    } else if (SPIFFS.exists(markerFileName)) {
      SPIFFS.remove(markerFileName);
    }
    if (listener != NULL) {
      listener->onListReplaced(entry.name);
    }
  }
  return installed;
}

// Replaces every list with the contents of an archive written by exportAll().
// Returns the number of lists imported, or -1 on error.
int DBWriteProcessor::importAll(String filePath) {
  return importArchive(filePath, NULL);
}

// Adds or replaces only the named lists with their copies in the archive;
// every other list, in the archive or on the device, is left as it is.
// Every name must be in the archive. The archive is fully checked (its
// checksum covers every list) before any list is touched.
// Returns the number of lists imported, or -1 on error.
int DBWriteProcessor::importLists(String filePath, const std::vector<String>& listNames) {
  if (listNames.empty()) {
    Serial.println("ERROR:No list to import");
    return -1;
  }
  std::vector<String> names;
  for (size_t i = 0; i < listNames.size(); i++) {
    String listName = listNames[i];
    listName.trim();
    if (!dbUtils->validateListName(listName.c_str())) {
      Serial.println("ERROR:List Name Invalid ->" + listName);
      return -1;
    }
    if (inSubset(&names, listName)) {
      Serial.println("ERROR:List named twice ->" + listName);
      return -1;
    }
    names.push_back(listName);
  }
  return importArchive(filePath, &names);
}

// Every name of the subset is in the archive, and the lists it would newly
// create fit within the max list count
bool DBWriteProcessor::checkArchiveSubset(File* in, String path, size_t listCount, const std::vector<String>* only) {
  for (size_t n = 0; n < only->size(); n++) {
    bool found = false;
    for (size_t i = 0; i < listCount && !found; i++) {
      DBArchiveEntry entry;
      found = DBFormatUtils::readArchiveEntryAt(*in, i, &entry) && entry.name == (*only)[n];
    }
    if (!found) {
      Serial.println("ERROR:List not in export file ->" + (*only)[n] + " in " + path);
      return false;
    }
  }
  int existing = dbUtils->listCount();
  if (existing < 0) {
    return false;
  }
  int created = 0;
  for (size_t n = 0; n < only->size(); n++) {
    if (!SPIFFS.exists(dbUtils->getListFileName((*only)[n]))) {
      created++;
    }
  }
  if (existing + created > maxListCount) {
    Serial.println("ERROR:List limit of " + String(maxListCount) + " reached, see setMaxListCount ->" + path);
    return false;
  }
  return true;
}

// importAll (only NULL) or importLists (only = the subset)
int DBWriteProcessor::importArchive(String filePath, const std::vector<String>* only) {
  String path = dbUtils->normalizeFilePath(filePath);
  if (path == "") {
    Serial.println("ERROR:Invalid file path ->" + filePath);
    return -1;
  }
  if (!SPIFFS.exists(path)) {
    Serial.println("ERROR:File not found ->" + path);
    return -1;
  }
  File in = SPIFFS.open(path, "r");
  if (!in) {
    Serial.println("Error opening file for reading ->" + path);
    return -1;
  }
  if (!DBFormatUtils::readMagic(in, QUARKDB_ARCHIVE_MAGIC)) {
    Serial.println("ERROR:Not a QuarkDB export file ->" + path);
    in.close();
    return -1;
  }
  uint32_t hash = (uint32_t)QUARKDB_FNV_OFFSET;
  size_t listCount = 0;
  uint32_t totalRecords = 0;
  size_t largestSection = 0;
  if (!readArchiveTable(&in, path, only != NULL, &hash, &listCount, &totalRecords, &largestSection)
      || (only != NULL && !checkArchiveSubset(&in, path, listCount, only))
      || !DBMemoryUtils::hasHeapFor(largestSection, maxRecordSize, path)) {
    in.close();
    return -1;
  }
  uint8_t* section = largestSection > 0 ? (uint8_t*)malloc(largestSection) : NULL;
  if (largestSection > 0 && section == NULL) {
    in.close();
    return -1;
  }
  uint32_t recordCount = 0;
  bool staged = stageArchiveSections(&in, path, listCount, only, section, &hash, &recordCount)
                && verifyArchiveTrailer(&in, path, hash, recordCount, totalRecords);
  free(section);
  if (!staged) {
    discardArchiveLists(&in, listCount, only);
    in.close();
    return -1;
  }
  bool committed = commitArchiveLists(&in, listCount, only);
  in.close();
  if (!committed) {
    return -1;
  }
  return only != NULL ? (int)only->size() : (int)listCount;
}

// Sets the max records a list can hold; addRecord()/addRecords() refuse
// records beyond it on plain and timestamp lists
void DBWriteProcessor::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
  timestampWriter->setMaxRecords(maxRecords);
}

// Sets the max size of a single record
// TBD: value is stored but not enforced by write operations yet
void DBWriteProcessor::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
}

// Sets the max number of lists the DB may hold (createList, importList and
// importAll refuse to go beyond it), capped at __QUARKDB_MAX_EXPORT_LISTS__
void DBWriteProcessor::setMaxListCount(int maxListCount) {
  this->maxListCount = dbUtils->clampMaxListCount(maxListCount);
}
