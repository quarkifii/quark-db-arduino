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
#include <ArduinoJson.h>
#include <SPI.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

DBWriteProcessor::DBWriteProcessor(byte fileMode) {
  this->fileMode = fileMode;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  dbUtils = new DBUtils();
  dbFilter = new DBFilterProcessor();
  plainWriter = new DBPlainListWriter(dbUtils, dbFilter, new DBPlainListReader(dbUtils, dbFilter));
  timestampWriter = new DBTimestampListWriter(dbUtils, dbFilter, new DBTimestampListReader(dbUtils, dbFilter));
}

// Checks the list name, recovers an interrupted rewrite, checks the list
// exists and picks the writer for its kind. NULL when the list cannot be
// written to.
DBListWriter* DBWriteProcessor::resolveList(String* listName) {
  listName->trim();
  if(!dbUtils->validateListName(listName->c_str())) {
    Serial.println("ERROR:List Name Invalid ->" + *listName );
    return NULL;
  }
  dbUtils->recoverList(*listName);
  if(!SPIFFS.exists(dbUtils->getListFileName(*listName))) {
    Serial.println("ERROR:List does not exist ->" + *listName );
    return NULL;
  }
  if (dbUtils->isTimestampList(*listName)) {
    return timestampWriter;
  }
  return plainWriter;
}

// Create a list in the filesystem. A timestamp enabled list gets a marker
// file next to its data file (see DBUtils::getTimestampMarkerFileName)
bool DBWriteProcessor::createList(String listName, bool isTimestamp) {
  listName.trim();
  if(!dbUtils->validateListName(listName.c_str())) {
    return false;
  }
  dbUtils->recoverList(listName);
  File file;
  String fileName = dbUtils->getListFileName(listName);
  if(SPIFFS.exists(fileName)) {
    Serial.println("ERROR:List already exists ->" + listName );
    return false;
  }
  // A marker without a list is left over from a create or delete that lost
  // power halfway. It must not make this new list timestamp enabled.
  String markerFileName = dbUtils->getTimestampMarkerFileName(listName);
  if(SPIFFS.exists(markerFileName) && !SPIFFS.remove(markerFileName)) {
    return false;
  }
  // The marker goes first: if power is lost before the data file exists the
  // list does not exist yet and the stale marker is cleaned up above
  if(isTimestamp && !dbUtils->writeTimestampState(listName, 0, QUARKDB_TS_OPEN_START, 0)) {
    SPIFFS.remove(markerFileName);
    return false;
  }
  file = SPIFFS.open(fileName, "w");
  if (!file) {
    Serial.println("Error opening file for writing");
    if(isTimestamp) {
      SPIFFS.remove(markerFileName);
    }
    return false;
  }
  file.close();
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
  if(!SPIFFS.remove(fileName)) {
    return false;
  }
  // The marker goes last; a stale one is cleaned up by the next createList()
  String markerFileName = dbUtils->getTimestampMarkerFileName(listName);
  if(SPIFFS.exists(markerFileName)) {
    SPIFFS.remove(markerFileName);
  }
  return true;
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
  DBListWriter* writer = resolveList(&listName);
  if (writer == NULL) {
    return -1;
  }
  return writer->updateRecords(listName, &filterDoc, jsonObject);
}

// Delete records in the list. Returns the number of matches, -1 on failure.
int DBWriteProcessor::deleteRecords(String listName, String selector) {
  JsonDocument filterDoc;
  if (deserializeJson(filterDoc, selector)) {
    Serial.println("ERROR: Invalid filter->" + selector);
    return -1;
  }
  DBListWriter* writer = resolveList(&listName);
  if (writer == NULL) {
    return -1;
  }
  return writer->deleteRecords(listName, &filterDoc);
}

// Add record in the list. Fails when the record is invalid for the list or
// the list already holds maxRecords records (on a timestamp list a record
// replacing a stored "_ts" always fits).
bool DBWriteProcessor::addRecord(String listName, JsonObject* jsonObject) {
  DBListWriter* writer = resolveList(&listName);
  if (writer == NULL) {
    return false;
  }
  DBRecordLine record;
  if (!writer->prepareRecord(listName, *jsonObject, &record)) {
    return false;
  }
  return writer->addRecords(listName, &record, 1) == 1;
}

// Add several records in one go, best effort: elements that are not valid
// records of the list are skipped and the rest are stored as far as
// maxRecords allows (see DBTimestampListWriter::addRecords for how a
// timestamp batch is cut). Returns the number stored, -1 when the list
// cannot be written to.
int DBWriteProcessor::addRecords(String listName, JsonArray documents) {
  DBListWriter* writer = resolveList(&listName);
  if (writer == NULL) {
    return -1;
  }
  int total = (int)documents.size();
  if (total == 0) {
    return 0;
  }
  DBRecordLine* records = new DBRecordLine[total];
  int count = 0;
  for (JsonVariant document : documents) {
    if (!document.is<JsonObject>()) {
      Serial.println("ERROR:Skipping element that is not an object ->" + listName);
      continue;
    }
    if (writer->prepareRecord(listName, document.as<JsonObject>(), &records[count])) {
      count++;
    }
  }
  int stored = writer->addRecords(listName, records, count);
  delete[] records;
  return stored;
}

// Sets the max records a list can hold; addRecord()/addRecords() refuse
// records beyond it
void DBWriteProcessor::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
  plainWriter->setMaxRecords(maxRecords);
  timestampWriter->setMaxRecords(maxRecords);
}

// Sets the max size of a single record
// TBD: value is stored but not enforced by write operations yet
void DBWriteProcessor::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
}
