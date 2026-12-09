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
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
}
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
  this->readProcessor = new DBReadProcessor(fileMode);
  this->writeProcessor = new DBWriteProcessor(fileMode);
  this->commandParser = new CommandParser(fileMode);
  commandParser->init(readProcessor, writeProcessor);
  return true;
}

// Sets the max records the lists in the DB can handle based on memory of the solution
void QuarkDB::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
  readProcessor->setMaxRecords(maxRecords);
  writeProcessor->setMaxRecords(maxRecords);
  commandParser->setMaxRecords(maxRecords);
}

// Sets the max record size each record in the list in the DB can handle based on memory of the solution
void QuarkDB::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
  readProcessor->setMaxRecordSize(maxRecordSize);
  writeProcessor->setMaxRecordSize(maxRecordSize);
  commandParser->setMaxRecordSize(maxRecordSize);
}

// Creates a list in the file system. With isTimestamp the list keeps its
// records sorted by the root "_ts" key (epoch milliseconds), which every
// record must then carry.
bool QuarkDB::createList(String listName, bool isTimestamp) {
  return writeProcessor->createList(listName, isTimestamp);
}
// True when the list exists and is timestamp enabled
bool QuarkDB::isTimestampList(String listName) {
  return readProcessor->isTimestampList(listName);
}
// Deletes a list in the file system
bool QuarkDB::deleteList(String listName) {
  return writeProcessor->deleteList(listName);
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
// TBD: not implemented yet, always returns false
bool QuarkDB::removeAllLists() {
  return false;
}

// Returns DB statistics
// TBD: not implemented yet, always returns nullptr
JsonDocument * QuarkDB::getDBStat() {
  return nullptr;
}
