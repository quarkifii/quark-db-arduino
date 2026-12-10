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

// Timestamp list reader implementation
#include "timestamp_list_reader.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif
#include <vector>

DBTimestampListReader::DBTimestampListReader(DBUtils* dbUtils, DBFilterProcessor* dbFilter) : DBBaseListReader(dbUtils, dbFilter) {
}

bool DBTimestampListReader::isRecordLine(const String& line, long long* timestamp) {
  long long lineTimestamp = 0;
  if (!dbUtils->getLineTimestamp(line, &lineTimestamp)) {
    return false;
  }
  if (timestamp != NULL) {
    *timestamp = lineTimestamp;
  }
  return true;
}

int DBTimestampListReader::getRecords(String listName, JsonObject filter, JsonDocument* result, int limitRows) {
  return getRecordsInRange(listName, filter, QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, true, result, limitRows);
}

// The marker caches the count and newest "_ts" for the list file size they
// were computed for (see DBUtils::readTimestampState). Reading never
// repairs the marker; that is left to the writer.
int DBTimestampListReader::countRecords(String listName, long long* lastTimestamp) {
  int count = 0;
  long long last = QUARKDB_TS_OPEN_START;
  size_t cachedSize = 0;
  if (dbUtils->readTimestampState(listName, &count, &last, &cachedSize)) {
    File dataFile = SPIFFS.open(dbUtils->getListFileName(listName), "r");
    if (dataFile && dataFile.size() == cachedSize) {
      dataFile.close();
      if (lastTimestamp != NULL) {
        *lastTimestamp = last;
      }
      return count;
    }
    if (dataFile) {
      dataFile.close();
    }
  }
  return DBBaseListReader::countRecords(listName, lastTimestamp);
}

// The file is sorted by "_ts": records before startTime are skipped without
// parsing, reading stops at the first record past endTime, and ascending
// results stream straight out. Descending results are read back in reverse
// through the offsets of the matching lines.
int DBTimestampListReader::getRecordsInRange(String listName, JsonObject filter, long long startTime, long long endTime,
                                             bool ascending, JsonDocument* result, int limitRows) {
  File dataFile = SPIFFS.open(dbUtils->getListFileName(listName), "r");
  if (!dataFile) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  String resultText = "[";
  int rowCount = 0;
  std::vector<uint32_t> matchOffsets;
  String line;
  long long timestamp = 0;
  uint32_t offset = 0;
  while (nextRecordLine(dataFile, &line, &timestamp, &offset)) {
    if (timestamp <= startTime) {
      continue;
    }
    if (timestamp >= endTime) {
      break;
    }
    if (!matches(filter, line)) {
      continue;
    }
    rowCount++;
    if (!ascending) {
      matchOffsets.push_back(offset);
    } else if (rowCount <= limitRows) {
      appendResult(resultText, line);
    }
  }
  if (!ascending) {
    int taken = 0;
    for (size_t i = matchOffsets.size(); i > 0 && taken < limitRows; i--, taken++) {
      if (!dataFile.seek(matchOffsets[i - 1])) {
        break;
      }
      line = dataFile.readStringUntil('\n');
      line.trim();
      appendResult(resultText, line);
    }
  }
  dataFile.close();
  return finishResult(resultText, result, rowCount);
}
