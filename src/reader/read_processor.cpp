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

//Reader implementation
#include "read_processor.h"
#include "../utils/db_utils.h"
#include "../utils/memory_utils.h"
#include "../filter/filter_processor.h"
#include "../utils/format_utils.h"
#include "list_reader.h"
#include "../writer/list_writer.h"
#include "../aggregate/aggregate_processor.h"
#include <ArduinoJson.h>
#include <SPI.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

DBReadProcessor::DBReadProcessor(byte fileMode) {
  this->fileMode = fileMode;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  this->maxListCount = __QUARKDB_MAX_LIST_COUNT__;
  this->cacheManager = NULL;
  dbUtils = new DBUtils();
  dbFilter = new DBFilterProcessor();
  dbAggregate = new DBAggregateProcessor();
  timestampReader = new DBTimestampListReader(dbUtils, dbFilter);
}

// Trims the list name, validates it, recovers any interrupted rewrite, and
// checks that the list file exists.
bool DBReadProcessor::prepareListRead(String* listName) {
  listName->trim();
  if (!dbUtils->validateListName(listName->c_str())) {
    return false;
  }
  dbUtils->recoverList(*listName);
  return SPIFFS.exists(dbUtils->getListFileName(*listName));
}

DBReadProcessor::~DBReadProcessor() {
  delete timestampReader;
  delete dbAggregate;
  delete dbFilter;
  delete dbUtils;
}

// Reads of lists held in the cache are served from memory. Not owned.
void DBReadProcessor::setCacheManager(DBCacheManager* cacheManager) {
  this->cacheManager = cacheManager;
}

//Get record count
int DBReadProcessor::getRecordCount(String listName) {
  if (!prepareListRead(&listName)) {
    return -1;
  }
  if (dbUtils->isTimestampList(listName)) {
    return timestampReader->countRecords(listName, NULL);
  }
  return this->queryJsonCount(listName);
}

//Get records in json Array. A timestamp list returns them in ascending
//"_ts" order, any other list in insertion order.
int DBReadProcessor::getRecords(String listName, String selector, JsonDocument* resultDoc, int limitRows) {
  JsonDocument filterDoc;
  if (deserializeJson(filterDoc, selector)) {
    Serial.println("ERROR: Invalid filter->" + selector);
    return -1;
  }
  if (!prepareListRead(&listName)) {
    return -1;
  }
  if (dbUtils->isTimestampList(listName)) {
    return timestampReader->getRecords(listName, filterDoc.as<JsonObject>(), resultDoc, limitRows);
  }
  return this->queryJson(listName, &filterDoc, resultDoc, limitRows);
}


//Get records in json Array. Works for JSON and compact lists alike: the
//reader hands out every record as a JsonDocument whatever the file format.
int DBReadProcessor::queryJson(String listName, JsonDocument* filterDoc, JsonDocument* resultDocument, int limitRows) {
  if (!prepareListRead(&listName)) {
    return -1;
  }
  JsonObject root = filterDoc->as<JsonObject>();
  if (cacheManager != NULL && cacheManager->ensureLoaded(listName)) {
    return cacheManager->getRecords(listName, root, resultDocument, limitRows);
  }
  String fileName = dbUtils->getListFileName(listName);
  DBListReader reader;
  if (!reader.open(fileName, maxRecordSize)) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  JsonArray results = resultDocument->to<JsonArray>();
  int rowCount = 0;
  JsonDocument record;
  int status;
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP) {
      continue;
    }
    bool mismatch = dbFilter->filterParse(root, record, false);
    if (mismatch) {
      continue;
    } else if (++rowCount <= limitRows) {
      record.remove(__QUARKDB_ROW_ID_KEY__);
      results.add(record.as<JsonVariantConst>());
    }
  }
  bool oom = reader.outOfMemory();
  reader.close();
  if (oom) {
    return -1;
  }
  return rowCount;
}

// Checks the aggregate type, element and selector shared by both aggregate
// calls. Leaves the parsed selector in filterDoc.
bool DBReadProcessor::parseAggregateRequest(String selector, String* aggregateElement, int aggregateType, JsonDocument* filterDoc) {
  if (!DBAggregateProcessor::isValidType(aggregateType)) {
    Serial.println("ERROR: Invalid aggregate type->" + String(aggregateType) + " (1=MAX 2=MIN 3=SUM 4=AVG 5=COUNT)");
    return false;
  }
  aggregateElement->trim();
  if (aggregateElement->length() == 0) {
    Serial.println("ERROR: Empty aggregate element");
    return false;
  }
  if (!DBMemoryUtils::validateJsonPath(*aggregateElement)) {
    Serial.println("ERROR: Aggregate element longer than " + String(__QUARKDB_MAX_JSON_PATH_LEN__) + " characters");
    return false;
  }
  DeserializationError error = deserializeJson(*filterDoc, selector);
  if (error) {
    Serial.println("ERROR: Invalid filter->" + selector);
    return false;
  }
  return true;
}

// Aggregates `element` over the records matching the selector. Writes the
// value, rounded to two decimals, to *result and returns how many records
// contributed, -1 on error. With no contributing record *result is 0; use
// hasValue() to tell whether that is a real SUM/COUNT or an undefined
// MAX/MIN/AVG.
int DBReadProcessor::getAggregate(String listName, String selector, String element, int aggregateType, double* result) {
  if (result != NULL) {
    *result = 0;
  }
  JsonDocument filterDoc;
  if (!parseAggregateRequest(selector, &element, aggregateType, &filterDoc)) {
    return -1;
  }
  DBAggregateGroups groups;
  int count = queryAggregate(listName, &filterDoc, element, "", aggregateType, &groups);
  if (count < 0) {
    return -1;
  }
  if (result != NULL) {
    *result = DBAggregateProcessor::roundValue(dbAggregate->value(groups.first(), aggregateType));
  }
  return count;
}

// Aggregates `aggregateElement` for each distinct value of `groupByElement`
// over the records matching the selector. The result document becomes an
// object with one member per group, {"BLR":43,"DEL":36.5}, in first-seen
// order; values are rounded to two decimals and stored as integers when
// they have no fraction. Returns the number of groups, -1 on error.
int DBReadProcessor::getAggregateByGroup(String listName, String selector, String aggregateElement, String groupByElement, int aggregateType, JsonDocument* resultDoc) {
  if (resultDoc == NULL) {
    Serial.println("ERROR: No result document");
    return -1;
  }
  JsonObject resultObject = resultDoc->to<JsonObject>();
  JsonDocument filterDoc;
  if (!parseAggregateRequest(selector, &aggregateElement, aggregateType, &filterDoc)) {
    return -1;
  }
  groupByElement.trim();
  if (groupByElement.length() == 0) {
    Serial.println("ERROR: Empty group by element");
    return -1;
  }
  if (!DBMemoryUtils::validateJsonPath(groupByElement)) {
    Serial.println("ERROR: Group by element longer than " + String(__QUARKDB_MAX_JSON_PATH_LEN__) + " characters");
    return -1;
  }
  DBAggregateGroups groups;
  int count = queryAggregate(listName, &filterDoc, aggregateElement, groupByElement, aggregateType, &groups);
  if (count < 0) {
    return -1;
  }
  for (DBAggregateGroup* group = groups.first(); group != NULL; group = group->next) {
    double value = DBAggregateProcessor::roundValue(dbAggregate->value(group, aggregateType));
    if (DBAggregateProcessor::isIntegral(value)) {
      resultObject[group->key] = (long long)value;
    } else {
      resultObject[group->key] = value;
    }
  }
  if (resultDoc->overflowed()) {
    Serial.println("Not enough memory for the aggregate result");
    return -1;
  }
  return groups.size();
}

// Streams the list once (JSON or compact format), feeding every record that
// matches the filter to the aggregate groups. Returns the number of records
// that contributed, or -1 on error / low memory.
int DBReadProcessor::queryAggregate(String listName, JsonDocument* filterDoc, String aggregateElement, String groupByElement, int aggregateType, DBAggregateGroups* groups) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return -1;
  }
  dbUtils->recoverList(listName);
  String fileName = dbUtils->getListFileName(listName);
  if (!SPIFFS.exists(fileName)) {
    return -1;
  }
  DBListReader reader;
  if (!reader.open(fileName, maxRecordSize)) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  JsonObject root = filterDoc->as<JsonObject>();
  int rowCount = 0;
  JsonDocument record;
  int status;
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP) {
      continue;
    }
    bool mismatch = dbFilter->filterParse(root, record, false);
    if (mismatch) {
      continue;
    }
    if (dbAggregate->accumulate(record.as<JsonVariant>(), aggregateElement, groupByElement, aggregateType, groups)) {
      rowCount++;
    } else if (groups->outOfMemory()) {
      reader.close();
      Serial.println("ERROR: Not enough free memory for more aggregate groups (" + String(groups->size()) + " so far)");
      return -1;
    }
  }
  bool oom = reader.outOfMemory();
  reader.close();
  if (oom) {
    return -1;
  }
  return rowCount;
}

//Query count
int DBReadProcessor::queryJsonCount(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return -1;
  }
  dbUtils->recoverList(listName);
  if (cacheManager != NULL && cacheManager->ensureLoaded(listName)) {
    return cacheManager->getRecordCount(listName);
  }
  String fileName = dbUtils->getListFileName(listName);
  if (!SPIFFS.exists(fileName)) {
    return -1;
  }
  DBListReader reader;
  if (!reader.open(fileName, maxRecordSize)) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  int rowCount = 0;
  JsonDocument record;
  int status;
  // Count only complete records so the count matches getRecords()
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_OK) {
      rowCount++;
    }
  }
  bool oom = reader.outOfMemory();
  reader.close();
  if (oom) {
    return -1;
  }
  return rowCount;
}

// Writes every readable record of the list through the writer.
// Returns the record count, or -1 on error.
int DBReadProcessor::exportListRecords(String listName, DBListWriter* writer) {
  DBListReader reader;
  if (!reader.open(dbUtils->getListFileName(listName), maxRecordSize)) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  // JSON to JSON copies the stored lines as they are; any other combination
  // re-encodes each record in the target format
  bool copyLines = !reader.isCompact() && !writer->isCompact();
  int count = 0;
  JsonDocument record;
  String jsonString;
  int status;
  while ((status = reader.next(&record, &jsonString)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP) {
      continue;
    }
    // Row ids are internal: a line holding one is written again without it
    bool numbered = !record[__QUARKDB_ROW_ID_KEY__].isUnbound();
    if (numbered) {
      record.remove(__QUARKDB_ROW_ID_KEY__);
    }
    bool written = copyLines && !numbered ? writer->writeJsonLine(jsonString) : writer->writeRecord(record.as<JsonVariantConst>());
    if (!written) {
      reader.close();
      return -1;
    }
    count++;
  }
  // Never export an incomplete copy: a record too large for the max record
  // size or heap cannot be read, so the export is refused instead
  if (reader.outOfMemory()) {
    reader.close();
    return -1;
  }
  if (reader.skippedOversized()) {
    Serial.println("ERROR:List has a record larger than max record size, raise it with setMaxRecordSize ->" + listName);
    reader.close();
    return -1;
  }
  reader.close();
  return count;
}

//Get records of a timestamp list whose "_ts" lies strictly between
//startTime and endTime, ordered by "_ts" ascending or descending.
//Fails (-1) on a list that is not timestamp enabled.
int DBReadProcessor::getRecordsInRange(String listName, String selector, long long startTime, long long endTime,
                                       bool ascending, JsonDocument* resultDoc, int limitRows) {
  JsonDocument filterDoc;
  if (deserializeJson(filterDoc, selector)) {
    Serial.println("ERROR: Invalid filter->" + selector);
    return -1;
  }
  if (!prepareListRead(&listName)) {
    return -1;
  }
  if (!dbUtils->isTimestampList(listName)) {
    Serial.println("ERROR: Not a timestamp list ->" + listName);
    return -1;
  }
  return timestampReader->getRecordsInRange(listName, filterDoc.as<JsonObject>(), startTime, endTime, ascending, resultDoc, limitRows);
}

//True when the list exists and is timestamp enabled
bool DBReadProcessor::isTimestampList(String listName) {
  return prepareListRead(&listName) && dbUtils->isTimestampList(listName);
}

// Exports a list to a file, as JSON lines or in the compact format. The
// target file is overwritten; a partially written file is removed on error.
// Returns the number of records exported, or -1 on error.
int DBReadProcessor::exportList(String listName, String filePath, bool isCompact) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    Serial.println("ERROR:List Name Invalid ->" + listName);
    return -1;
  }
  String path = dbUtils->normalizeFilePath(filePath);
  if (path == "" || dbUtils->isDBPath(path)) {
    Serial.println("ERROR:Invalid export path ->" + filePath);
    return -1;
  }
  dbUtils->recoverList(listName);
  if (!SPIFFS.exists(dbUtils->getListFileName(listName))) {
    Serial.println("ERROR:List does not exist ->" + listName);
    return -1;
  }
  DBListWriter writer;
  if (!writer.open(path, isCompact, false)) {
    Serial.println("Error opening file for writing ->" + path);
    SPIFFS.remove(path);
    return -1;
  }
  int count = exportListRecords(listName, &writer);
  if (!writer.close() || count < 0) {
    Serial.println("Error writing file ->" + path);
    SPIFFS.remove(path);
    return -1;
  }
  return count;
}

// ---- exportAll ----
// The archive format is in utils/format_utils.h. Writing it takes two
// passes over the lists: pass 1 measures every list's section and writes
// the table of contents, pass 2 writes the sections, then the trailer.

// Pass 1 for one list: its format, record count and section size.
// Returns the section size in bytes, or -1 on error.
int DBReadProcessor::measureListSection(DBArchiveEntry* entry) {
  dbUtils->recoverList(entry->name);
  DBListReader reader;
  if (!reader.open(dbUtils->getListFileName(entry->name), maxRecordSize)) {
    Serial.println("Error opening file for reading ->" + entry->name);
    return -1;
  }
  entry->compact = reader.isCompact();
  entry->timestamp = dbUtils->isTimestampList(entry->name);
  entry->recordCount = 0;
  uint32_t sectionSize = 0;
  JsonDocument record;
  int status;
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP) {
      continue;
    }
    record.remove(__QUARKDB_ROW_ID_KEY__);
    size_t frameSize = DBFormatUtils::frameSize(record.as<JsonVariantConst>());
    if (frameSize == 0) {
      Serial.println("ERROR:Record cannot be exported ->" + entry->name);
      return -1;
    }
    sectionSize += (uint32_t)frameSize;
    entry->recordCount++;
  }
  if (reader.outOfMemory()) {
    return -1;
  }
  if (reader.skippedOversized()) {
    Serial.println("ERROR:List has a record larger than max record size, raise it with setMaxRecordSize ->" + entry->name);
    return -1;
  }
  return (int)sectionSize;
}

// Pass 1: measures each list and writes its table entry. The record counts
// are kept so pass 2 can check that no list changed in between.
bool DBReadProcessor::writeArchiveTable(DBHashPrint* out, std::vector<String>* names, std::vector<uint32_t>* recordCounts, uint32_t* totalRecords) {
  uint8_t countBytes[2] = {(uint8_t)(names->size() & 0xFF), (uint8_t)((names->size() >> 8) & 0xFF)};
  if (out->write(countBytes, 2) != 2) {
    return false;
  }
  uint32_t offset = DBFormatUtils::archiveSectionsOffset(names->size());
  *totalRecords = 0;
  for (size_t i = 0; i < names->size(); i++) {
    DBArchiveEntry entry;
    entry.name = (*names)[i];
    int sectionSize = measureListSection(&entry);
    if (sectionSize < 0) {
      return false;
    }
    entry.start = offset;
    entry.end = offset + (uint32_t)sectionSize;
    if (!DBFormatUtils::writeArchiveEntry(*out, &entry)) {
      return false;
    }
    offset = entry.end;
    *totalRecords += entry.recordCount;
    recordCounts->push_back(entry.recordCount);
  }
  return true;
}

// Pass 2 for one list: its records as frames
bool DBReadProcessor::writeListSection(DBHashPrint* out, String listName, uint32_t expectedRecords) {
  DBListReader reader;
  if (!reader.open(dbUtils->getListFileName(listName), maxRecordSize)) {
    Serial.println("Error opening file for reading ->" + listName);
    return false;
  }
  uint32_t written = 0;
  JsonDocument record;
  int status;
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP) {
      continue;
    }
    record.remove(__QUARKDB_ROW_ID_KEY__);
    if (!DBFormatUtils::writeFrame(*out, record.as<JsonVariantConst>())) {
      return false;
    }
    written++;
  }
  if (reader.outOfMemory()) {
    return false;
  }
  // The list must not have changed between the two passes
  if (written != expectedRecords) {
    Serial.println("ERROR:List changed during export ->" + listName);
    return false;
  }
  return true;
}

// Pass 2: every list's section, in table order
bool DBReadProcessor::writeArchiveSections(DBHashPrint* out, std::vector<String>* names, std::vector<uint32_t>* recordCounts) {
  for (size_t i = 0; i < names->size(); i++) {
    if (!writeListSection(out, (*names)[i], (*recordCounts)[i])) {
      return false;
    }
  }
  return true;
}

// The trailer: end marker, record count and the checksum of all before it
bool DBReadProcessor::writeArchiveTrailer(File* out, DBHashPrint* hashed, uint32_t totalRecords) {
  uint8_t trailer[QUARKDB_ARCHIVE_TRAILER_LEN];
  trailer[0] = QUARKDB_ARCHIVE_END;
  DBFormatUtils::writeU32(trailer + 1, totalRecords);
  if (hashed->write(trailer, 5) != 5) {
    return false;
  }
  DBFormatUtils::writeU32(trailer + 5, hashed->hash());
  return out->write(trailer + 5, 4) == 4;
}

// Exports every list into one archive file.
// Returns the number of lists exported, or -1 on error.
int DBReadProcessor::exportAll(String filePath) {
  std::vector<String> names;
  if (!dbUtils->listNames(&names)) {
    return -1;
  }
  return exportArchive(filePath, &names);
}

// Exports the named lists, in the given order, into one archive file of the
// same format as exportAll(). Every list must exist and appear once.
// Returns the number of lists exported, or -1 on error.
int DBReadProcessor::exportLists(String filePath, const std::vector<String>& listNames) {
  std::vector<String> names;
  for (size_t i = 0; i < listNames.size(); i++) {
    String listName = listNames[i];
    listName.trim();
    if (!dbUtils->validateListName(listName.c_str())) {
      Serial.println("ERROR:List Name Invalid ->" + listName);
      return -1;
    }
    for (size_t j = 0; j < names.size(); j++) {
      if (names[j] == listName) {
        Serial.println("ERROR:List named twice ->" + listName);
        return -1;
      }
    }
    dbUtils->recoverList(listName);
    if (!SPIFFS.exists(dbUtils->getListFileName(listName))) {
      Serial.println("ERROR:List does not exist ->" + listName);
      return -1;
    }
    names.push_back(listName);
  }
  return exportArchive(filePath, &names);
}

// Writes the archive of the given lists (see utils/format_utils.h).
// Returns the number of lists exported, or -1 on error.
int DBReadProcessor::exportArchive(String filePath, std::vector<String>* names) {
  String path = dbUtils->normalizeFilePath(filePath);
  if (path == "" || dbUtils->isDBPath(path)) {
    Serial.println("ERROR:Invalid export path ->" + filePath);
    return -1;
  }
  if ((int)names->size() > maxListCount) {
    Serial.println("ERROR:Too many lists to export, at most " + String(maxListCount) + " (see setMaxListCount)");
    return -1;
  }
  File out = SPIFFS.open(path, "w");
  if (!out) {
    Serial.println("Error opening file for writing ->" + path);
    return -1;
  }
  DBHashPrint hashed(&out);
  std::vector<uint32_t> recordCounts;
  uint32_t totalRecords = 0;
  bool writeOk = out.write(QUARKDB_ARCHIVE_MAGIC, QUARKDB_MAGIC_LEN) == QUARKDB_MAGIC_LEN
                 && writeArchiveTable(&hashed, names, &recordCounts, &totalRecords)
                 && writeArchiveSections(&hashed, names, &recordCounts)
                 && writeArchiveTrailer(&out, &hashed, totalRecords);
  out.close();
  if (!writeOk) {
    Serial.println("Error writing file ->" + path);
    SPIFFS.remove(path);
    return -1;
  }
  return (int)names->size();
}

// Names of all lists for the CLI; compact lists are marked
String DBReadProcessor::getListNames() {
  std::vector<String> names;
  if (!dbUtils->listNames(&names)) {
    return "ERROR : File error";
  }
  if (names.size() == 0) {
    return " No Lists Found";
  }
  String lists = "Lists found are..";
  for (size_t i = 0; i < names.size(); i++) {
    lists = lists + "\n" + names[i];
    if (dbUtils->isCompactList(names[i])) {
      lists = lists + " [compact]";
    } else if (dbUtils->isTimestampList(names[i])) {
      lists = lists + " [timestamp]";
    } else if (cacheManager != NULL && cacheManager->isEnabled(names[i])) {
      lists = lists + " [cached]";
    }
  }
  return lists;
}

// Sets the max records the list can hold
// TBD: value is stored but not enforced by read operations yet
void DBReadProcessor::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
}

// Sets the max size of a single record
// TBD: value is stored but not enforced by read operations yet
void DBReadProcessor::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
}

// Sets the max number of lists exportAll() bundles, capped at
// __QUARKDB_MAX_EXPORT_LISTS__
void DBReadProcessor::setMaxListCount(int maxListCount) {
  this->maxListCount = dbUtils->clampMaxListCount(maxListCount);
}
