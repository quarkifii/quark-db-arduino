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

#ifndef QUARK_DB_UTIL_READ_H
#define QUARK_DB_UTIL_READ_H
#define __QUARKDB_JSON_STRING_SIZE__ 500
#define __QUARKDB_FILTER_SIZE__  500
#define __QUARKDB_UPDATE_CMD_SIZE__  700
#define __QUARKDB_MAX_RECORDS__  300
#define __QUARKDB_MAX_RECORD_SIZE__  500
#define QUARKDB_SPIFFS_FILE_TYPE  2
// SPIFFS paths are at most 31 characters: "/__quarkdb__/" + name + ".jsonl"
#define __QUARKDB_MAX_LIST_NAME_LEN__  12
// Root level key holding the record timestamp (epoch milliseconds) in a
// timestamp enabled list
#define __QUARKDB_TS_KEY__  "_ts"
// Largest accepted "_ts" value: 2^53 - 1, the largest integer JSON tooling
// (JavaScript, doubles) represents exactly. Far beyond any epoch millisecond.
#define __QUARKDB_TS_MAX_VALUE__  9007199254740991LL
// Exclusive range bounds that include every valid "_ts", for
// QuarkDB::getRecords(list, selector, start, end, ascending, doc)
#define QUARKDB_TS_OPEN_START  (-1LL)
#define QUARKDB_TS_OPEN_END  (__QUARKDB_TS_MAX_VALUE__ + 1)

#include <Arduino.h>
#include <ArduinoJson.h>

class DBUtils {
  public:
    DBUtils();
    bool validateListName(const char* instr);
    bool isTokenDigit(const char* instr);
    String getListFileName(String listName);
    String getTempFileName(String listName);
    String getNewFileName(String listName);
    String getTimestampMarkerFileName(String listName);
    bool isTimestampList(String listName);
    bool readTimestampState(String listName, int* count, long long* lastTimestamp, size_t* fileSize);
    bool writeTimestampState(String listName, int count, long long lastTimestamp, size_t fileSize);
    bool clearTimestampState(String listName);
    bool installNewFile(String listName);
    bool recoverList(String listName);
    bool getTimestamp(JsonVariantConst value, long long* timestamp);
    bool getLineTimestamp(const String& jsonLine, long long* timestamp);
    void serializeTimestampRecord(JsonObject document, long long timestamp, String& out);
    bool parseTimestampText(const char* text, long long* timestamp);
};

#endif
