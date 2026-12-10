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

// Abstract base reader for line-oriented list kinds (such as timestamp
// lists). Holds shared line walking, selector matching, counting, and result
// array assembly while each subclass defines what a valid stored record is
// and in what order records are returned.
#ifndef QUARK_DB_BASE_LIST_READER_H
#define QUARK_DB_BASE_LIST_READER_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include <FS.h>
#include "../utils/db_utils.h"
#include "../filter/filter_processor.h"

class DBBaseListReader {
  public:
    DBBaseListReader(DBUtils* dbUtils, DBFilterProcessor* dbFilter);
    virtual ~DBBaseListReader() {}
    // True when a stored line is a complete record of this kind of list.
    // On a timestamp list timestamp receives its "_ts".
    virtual bool isRecordLine(const String& line, long long* timestamp) = 0;
    // Records matching the filter, in the order this kind of list defines.
    // Returns the number of matches; at most limitRows go into result.
    virtual int getRecords(String listName, JsonObject filter, JsonDocument* result, int limitRows) = 0;
    // Number of records in the list, -1 if it cannot be read.
    // lastTimestamp (optional) receives the "_ts" of the last record.
    virtual int countRecords(String listName, long long* lastTimestamp);
    // Next record line of the file, skipping blank and invalid lines.
    // offset (optional) receives the position the line starts at.
    bool nextRecordLine(File& file, String* line, long long* timestamp, uint32_t* offset);
    // True when the record line matches the filter
    bool matches(JsonObject filter, const String& line);
  protected:
    DBUtils* dbUtils;
    DBFilterProcessor* dbFilter;
    void appendResult(String& resultText, const String& line);
    int finishResult(String& resultText, JsonDocument* result, int rowCount);
};

#endif
