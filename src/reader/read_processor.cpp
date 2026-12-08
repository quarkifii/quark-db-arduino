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
#include "../filter/filter_processor.h"
#include "../utils/format_utils.h"
#include "list_reader.h"
#include "../writer/list_writer.h"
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
  dbUtils = new DBUtils();
  dbFilter = new DBFilterProcessor();
}

//Get record count
int DBReadProcessor::getRecordCount(String listName) {
  return this->queryJsonCount(listName);
}

//Get records in json Array
int DBReadProcessor::getRecords(String listName, String filter, JsonDocument* resultDoc, int limitRows) {
  JsonDocument filterDoc;
  DeserializationError error = deserializeJson(filterDoc, filter);
  if (error) {
    Serial.println("ERROR: Invalid filter->" + filter);
    return -1;
  }
  return this->queryJson(listName, &filterDoc, resultDoc , limitRows);
}


//Get records in json Array. Works for JSON and compact lists alike: the
//reader hands out every record as a JsonDocument whatever the file format.
int DBReadProcessor::queryJson(String listName, JsonDocument* filterDoc, JsonDocument* resultDocument, int limitRows) {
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
      results.add(record.as<JsonVariantConst>());
    }
  }
  reader.close();
  return rowCount;
}

//Query count
int DBReadProcessor::queryJsonCount(String listName) {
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
  int rowCount = 0;
  JsonDocument record;
  int status;
  // Count only complete records so the count matches getRecords()
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_OK) {
      rowCount++;
    }
  }
  reader.close();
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
    bool written = copyLines ? writer->writeJsonLine(jsonString) : writer->writeRecord(record.as<JsonVariantConst>());
    if (!written) {
      reader.close();
      return -1;
    }
    count++;
  }
  // Never export an incomplete copy: a record too large for the max record
  // size cannot be read, so the export is refused instead
  if (reader.skippedOversized()) {
    Serial.println("ERROR:List has a record larger than max record size, raise it with setMaxRecordSize ->" + listName);
    reader.close();
    return -1;
  }
  reader.close();
  return count;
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
  entry->recordCount = 0;
  uint32_t sectionSize = 0;
  JsonDocument record;
  int status;
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    if (status == QUARKDB_RECORD_SKIP) {
      continue;
    }
    size_t frameSize = DBFormatUtils::frameSize(record.as<JsonVariantConst>());
    if (frameSize == 0) {
      Serial.println("ERROR:Record cannot be exported ->" + entry->name);
      return -1;
    }
    sectionSize += (uint32_t)frameSize;
    entry->recordCount++;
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
    if (!DBFormatUtils::writeFrame(*out, record.as<JsonVariantConst>())) {
      return false;
    }
    written++;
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
  String path = dbUtils->normalizeFilePath(filePath);
  if (path == "" || dbUtils->isDBPath(path)) {
    Serial.println("ERROR:Invalid export path ->" + filePath);
    return -1;
  }
  std::vector<String> names;
  if (!dbUtils->listNames(&names)) {
    return -1;
  }
  if ((int)names.size() > maxListCount) {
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
                 && writeArchiveTable(&hashed, &names, &recordCounts, &totalRecords)
                 && writeArchiveSections(&hashed, &names, &recordCounts)
                 && writeArchiveTrailer(&out, &hashed, totalRecords);
  out.close();
  if (!writeOk) {
    Serial.println("Error writing file ->" + path);
    SPIFFS.remove(path);
    return -1;
  }
  return (int)names.size();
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
