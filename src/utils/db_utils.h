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

// List utilities: the names, files and folder of the lists in the file
// system, validation of list names and of user supplied file paths, the
// crash-safe ".tmp"/".new" rewrite protocol and its recovery, and list
// enumeration. Format and memory concerns live in format_utils.h and
// memory_utils.h.
#ifndef QUARK_DB_UTIL_READ_H
#define QUARK_DB_UTIL_READ_H
#define __QUARKDB_JSON_STRING_SIZE__ 500
#define __QUARKDB_FILTER_SIZE__  500
#define __QUARKDB_UPDATE_CMD_SIZE__  700
#define __QUARKDB_MAX_RECORDS__  300
#define __QUARKDB_MAX_RECORD_SIZE__  500
// Default for the number of lists the DB may hold; QuarkDB::setMaxListCount()
// changes it up to __QUARKDB_MAX_EXPORT_LISTS__ (utils/format_utils.h)
#define __QUARKDB_MAX_LIST_COUNT__  100
#define QUARKDB_SPIFFS_FILE_TYPE  2
// SPIFFS paths are at most 31 characters: "/__quarkdb__/" + name + ".jsonl"
#define __QUARKDB_MAX_LIST_NAME_LEN__  12
#define __QUARKDB_MAX_PATH_LEN__  31
#define QUARKDB_FOLDER "/__quarkdb__/"
// Array indexes in json paths ("a[5]", "a.5") are limited to this many digits
#define __QUARKDB_MAX_INDEX_DIGITS__  9
// Root level key holding the record timestamp (epoch milliseconds) in a
// timestamp enabled list
#define __QUARKDB_TS_KEY__  "_ts"
// Reserved root level key: the id of a record in a list with cloud backup
// (see writer/row_ids.h). Never part of query results or exports
#define __QUARKDB_ROW_ID_KEY__  "_idx"
// Largest accepted "_ts" value: 2^53 - 1, the largest integer JSON tooling
// (JavaScript, doubles) represents exactly. Far beyond any epoch millisecond.
#define __QUARKDB_TS_MAX_VALUE__  9007199254740991LL
// Exclusive range bounds that include every valid "_ts", for
// QuarkDB::getRecords(list, selector, start, end, ascending, doc)
#define QUARKDB_TS_OPEN_START  (-1LL)
#define QUARKDB_TS_OPEN_END  (__QUARKDB_TS_MAX_VALUE__ + 1)

#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>

class DBUtils {
  public:
    DBUtils();
    bool validateListName(const char* instr);
    bool isTokenDigit(const char* instr);
    String getListFileName(String listName);
    String getTempFileName(String listName);
    String getNewFileName(String listName);
    String getTimestampMarkerFileName(String listName);
    String getCacheMarkerFileName(String listName);
    bool isTimestampList(String listName);
    bool readTimestampState(String listName, int* count, long long* lastTimestamp, size_t* fileSize);
    bool writeTimestampState(String listName, int count, long long lastTimestamp, size_t fileSize);
    bool clearTimestampState(String listName);
    bool installNewFile(String listName);
    bool recoverList(String listName);
    // Cloud sync files of a list (see sync/oplog.h)
    String getSyncMetaFileName(String listName);
    String getOplogFileName(String listName);
    String getRestoreFileName(String listName);
    // Local changes waiting to be replayed on top of a restored list
    String getReplayFileName(String listName);
    String getSyncOffFileName(String listName);
    String getNewSyncMetaFileName(String listName);
    // Random id identifying one incarnation of a list to the cloud
    String generateInstanceId();
    // 32 bit value from the hardware random source
    unsigned long randomValue();
    // CRC-32 (IEEE 802.3, same result as zlib's crc32()): pass 0 to start,
    // the previous result to continue over the next block
    static unsigned long crc32(unsigned long crc, const char* data, size_t length);
    String normalizeFilePath(String filePath);
    bool isDBPath(String filePath);
    bool isCompactList(String listName);
    String listNameFromPath(String path);
    bool listNames(std::vector<String>* names);
    int listCount();
    int clampMaxListCount(int maxListCount);
    JsonVariant navigateJsonPath(JsonVariant root, const char* path);
    bool getTimestamp(JsonVariantConst value, long long* timestamp);
    bool getLineTimestamp(const String& jsonLine, long long* timestamp);
    void serializeTimestampRecord(JsonObject document, long long timestamp, String& out);
    bool parseTimestampText(const char* text, long long* timestamp);
};

#endif
