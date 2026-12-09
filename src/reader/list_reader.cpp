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

// Common list reading and the plain list reader
#include "list_reader.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

DBListReader::DBListReader(DBUtils* dbUtils, DBFilterProcessor* dbFilter) {
  this->dbUtils = dbUtils;
  this->dbFilter = dbFilter;
}

bool DBListReader::nextRecordLine(File& file, String* line, long long* timestamp, uint32_t* offset) {
  while (file.available()) {
    uint32_t position = file.position();
    *line = file.readStringUntil('\n');
    line->trim();
    if (*line == "" || !isRecordLine(*line, timestamp)) {
      continue;
    }
    if (offset != NULL) {
      *offset = position;
    }
    return true;
  }
  return false;
}

bool DBListReader::matches(JsonObject filter, const String& line) {
  JsonDocument lineDocument;
  if (deserializeJson(lineDocument, line)) {
    return false;
  }
  return !dbFilter->filterParse(filter, lineDocument, false);
}

int DBListReader::countRecords(String listName, long long* lastTimestamp) {
  File dataFile = SPIFFS.open(dbUtils->getListFileName(listName), "r");
  if (!dataFile) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  int rowCount = 0;
  String line;
  long long timestamp = 0;
  while (nextRecordLine(dataFile, &line, &timestamp, NULL)) {
    rowCount++;
    if (lastTimestamp != NULL) {
      *lastTimestamp = timestamp;
    }
  }
  dataFile.close();
  return rowCount;
}

// Adds one record to the JSON array text being built
void DBListReader::appendResult(String& resultText, const String& line) {
  if (resultText == "[") {
    resultText = resultText + line;
  } else {
    resultText = resultText + "\n," + line;
  }
}

// Closes the JSON array text and parses it into the result document
int DBListReader::finishResult(String& resultText, JsonDocument* result, int rowCount) {
  resultText = resultText + "]";
  if (deserializeJson(*result, resultText)) {
    Serial.println("Not enough size or incorrect json document");
    return -1;
  }
  return rowCount;
}

// ---------------------------------------------------------- plain list ----

DBPlainListReader::DBPlainListReader(DBUtils* dbUtils, DBFilterProcessor* dbFilter) : DBListReader(dbUtils, dbFilter) {
}

// Any complete JSON line is a record
bool DBPlainListReader::isRecordLine(const String& line, long long* /*timestamp*/) {
  JsonDocument lineDocument;
  return !deserializeJson(lineDocument, line);
}

// Streams the matches in insertion order
int DBPlainListReader::getRecords(String listName, JsonObject filter, JsonDocument* result, int limitRows) {
  File dataFile = SPIFFS.open(dbUtils->getListFileName(listName), "r");
  if (!dataFile) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  String resultText = "[";
  int rowCount = 0;
  String line;
  while (nextRecordLine(dataFile, &line, NULL, NULL)) {
    if (!matches(filter, line)) {
      continue;
    }
    if (++rowCount <= limitRows) {
      appendResult(resultText, line);
    }
  }
  dataFile.close();
  return finishResult(resultText, result, rowCount);
}
