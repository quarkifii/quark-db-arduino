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
  dbUtils = new DBUtils();
  dbFilter = new DBFilterProcessor();
  plainReader = new DBPlainListReader(dbUtils, dbFilter);
  timestampReader = new DBTimestampListReader(dbUtils, dbFilter);
}

// Checks the list name, recovers an interrupted rewrite and picks the reader
// for the kind of the list. NULL when the name is invalid or the list does
// not exist.
DBListReader* DBReadProcessor::resolveList(String* listName, bool* isTimestamp) {
  listName->trim();
  if (!dbUtils->validateListName(listName->c_str())) {
    return NULL;
  }
  dbUtils->recoverList(*listName);
  if (!SPIFFS.exists(dbUtils->getListFileName(*listName))) {
    return NULL;
  }
  *isTimestamp = dbUtils->isTimestampList(*listName);
  if (*isTimestamp) {
    return timestampReader;
  }
  return plainReader;
}

//Get record count
int DBReadProcessor::getRecordCount(String listName) {
  bool isTimestamp = false;
  DBListReader* reader = resolveList(&listName, &isTimestamp);
  if (reader == NULL) {
    return -1;
  }
  return reader->countRecords(listName, NULL);
}

//Get records in json Array. A timestamp list returns them in ascending
//"_ts" order, any other list in insertion order.
int DBReadProcessor::getRecords(String listName, String selector, JsonDocument* resultDoc, int limitRows) {
  JsonDocument filterDoc;
  if (deserializeJson(filterDoc, selector)) {
    Serial.println("ERROR: Invalid filter->" + selector);
    return -1;
  }
  bool isTimestamp = false;
  DBListReader* reader = resolveList(&listName, &isTimestamp);
  if (reader == NULL) {
    return -1;
  }
  return reader->getRecords(listName, filterDoc.as<JsonObject>(), resultDoc, limitRows);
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
  bool isTimestamp = false;
  if (resolveList(&listName, &isTimestamp) == NULL) {
    return -1;
  }
  if (!isTimestamp) {
    Serial.println("ERROR: Not a timestamp list ->" + listName);
    return -1;
  }
  return timestampReader->getRecordsInRange(listName, filterDoc.as<JsonObject>(), startTime, endTime, ascending, resultDoc, limitRows);
}

//True when the list exists and is timestamp enabled
bool DBReadProcessor::isTimestampList(String listName) {
  bool isTimestamp = false;
  return resolveList(&listName, &isTimestamp) != NULL && isTimestamp;
}

// List name for a file in the DB folder, or "" if the file is not a list.
// A ".new" file without its list file is a list whose rewrite was
// interrupted mid-swap; it is still listed and gets installed on its next
// access. ".tmp" files are incomplete and never listed, and ".ts" marker
// files only tag their list, which is listed with a "(timestamp)" suffix.
String DBReadProcessor::listNameFromPath(String path) {
  if (!path.startsWith("/__quarkdb__/")) {
    return "";
  }
  String name = path.substring(path.lastIndexOf("/") + 1, path.lastIndexOf("."));
  bool isList = path.endsWith(".jsonl") ||
                (path.endsWith(".new") && !SPIFFS.exists(dbUtils->getListFileName(name)));
  if (!isList) {
    return "";
  }
  if (dbUtils->isTimestampList(name)) {
    return name + " (timestamp)";
  }
  return name;
}

String DBReadProcessor::getListNames() {
  String lists = "Lists found are..";
  #if defined (ESP8266)
  Dir dir = SPIFFS.openDir("/");
     while (dir.next()) {
       String listName = listNameFromPath(dir.fileName());
       if (listName != "") {
         lists = lists + "\n" + listName;
       }
     }
     if(lists == "Lists found are..") {
       return " No Lists Found";
     }
     return lists;
  #elif defined(ESP32)
    File root = SPIFFS.open("/");
    if(!root.isDirectory()){
        Serial.println(" - not a directory");
        return "ERROR : File error";
    }
    File file = root.openNextFile();
    String fileName;
    while(file){
     fileName = String(file.path());
     String listName = listNameFromPath(fileName);
     if(listName != "") {
        lists = lists + "\n" + listName;
     }
     file.close();
     file = root.openNextFile();
    }
    root.close();
    if(lists == "Lists found are..") {
      return " No Lists Found";
    }
    return lists;
  #endif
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
