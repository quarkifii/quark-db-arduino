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

// Reader interface. Resolves a list (name, recovery, kind) and hands the
// read over to the reader of that kind: DBPlainListReader or
// DBTimestampListReader.
#ifndef QUARK_DB_READ_H
#define QUARK_DB_READ_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include "../utils/db_utils.h"
#include "../filter/filter_processor.h"
#include "list_reader.h"
#include "timestamp_list_reader.h"

class DBReadProcessor {
  private:
    byte fileMode;
    int chipSelect;
    int maxRecords;
    int maxRecordSize;
    DBUtils* dbUtils; 
    DBFilterProcessor* dbFilter; 
    DBPlainListReader* plainReader;
    DBTimestampListReader* timestampReader;
    DBListReader* resolveList(String* listName, bool* isTimestamp);
    String listNameFromPath(String path);
  public:
    DBReadProcessor(byte fileMode);
    int getRecordCount(String listName);
    int getRecords(String listName, String selector, JsonDocument* resultDoc , int limitRows);
    int getRecordsInRange(String listName, String selector, long long startTime, long long endTime,
                          bool ascending, JsonDocument* resultDoc, int limitRows);
    bool isTimestampList(String listName);
    void setMaxRecords(int maxRecords);
    void setMaxRecordSize(int maxRecords);
    String getListNames();
};

#endif
