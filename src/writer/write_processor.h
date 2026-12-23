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

// Interface for all write operations. Creates and deletes lists, recovers
// interrupted rewrites, and dispatches writes to the format-aware streaming
// writer (plain JSON and compact MessagePack) or DBTimestampListWriter
// (timestamp series lists).
#ifndef QUARK_DB_WRITE_H
#define QUARK_DB_WRITE_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include "../utils/db_utils.h"
#include "../filter/filter_processor.h"
#include "write_listener.h"
#include "list_writer.h"
#include "row_ids.h"
#include "../reader/list_reader.h"
#include "../reader/timestamp_list_reader.h"
#include "timestamp_list_writer.h"
#include "../cache/cache_manager.h"
#include <vector>

class DBWriteProcessor {
  
  private:
    byte fileMode;
    int chipSelect;
    int maxRecords;
    int maxRecordSize;
    int maxListCount;
    String databaseName;
    DBUtils* dbUtils; 
    DBFilterProcessor* dbFilter; 
    DBWriteListener* listener;
    DBTimestampListReader* timestampReader;
    DBTimestampListWriter* timestampWriter;
    DBCacheManager* cacheManager;
    bool prepareListWrite(String* listName);
    bool createListInternal(String listName, bool isCompact, bool isTimestamp);
    int countJsonRecords(String listName);
    int updateFromJson(String listName, JsonDocument* filterDoc, String updateObjectJson, DBRowIds* ids);
    int deleteFromJson(String listName, JsonDocument* filterDoc, DBRowIds* ids);
    int rewriteList(String listName, JsonDocument* filterDoc, const String* updateObjectJson, DBRowIds* ids);
    bool repairList(String listName);
    bool listLimitReached(String listName);
    // importList phases
    bool loadFile(String path, uint8_t** data, size_t* size);
    int stageListFromFile(String path, bool isCompact, String tempFileName);
    bool installStagedList(String listName);
    // importAll / importLists phases
    int importArchive(String filePath, const std::vector<String>* only);
    bool readArchiveTable(File* in, String path, bool subset, uint32_t* hash, size_t* listCount, uint32_t* totalRecords, size_t* largestSection);
    bool checkArchiveSubset(File* in, String path, size_t listCount, const std::vector<String>* only);
    bool stageArchiveSection(File* in, String path, DBArchiveEntry* entry, bool stage, uint8_t* section, uint32_t* hash, uint32_t* recordCount);
    bool stageArchiveSections(File* in, String path, size_t listCount, const std::vector<String>* only, uint8_t* section, uint32_t* hash, uint32_t* recordCount);
    bool verifyArchiveTrailer(File* in, String path, uint32_t hash, uint32_t recordCount, uint32_t totalRecords);
    void discardArchiveLists(File* in, size_t listCount, const std::vector<String>* only);
    bool commitArchiveLists(File* in, size_t listCount, const std::vector<String>* only);
  public:
    DBWriteProcessor(byte fileMode);
    ~DBWriteProcessor();
    DBWriteProcessor(const DBWriteProcessor&) = delete;
    DBWriteProcessor& operator=(const DBWriteProcessor&) = delete;
    void setCacheManager(DBCacheManager* cacheManager);
    bool createList(String listName, bool isCompact = false);
    bool createTimedList(String listName);
    bool deleteList(String listName);
    bool deleteAllLists();
    int updateRecords(String listName , String selector,JsonObject* jsonObject);
    int deleteRecords(String listName , String selector);
    bool addRecord(String listName, JsonObject* jsonObject);
    int addRecords(String listName, JsonArray documents);
    int importList(String listName, String filePath, bool isCompact);
    int importAll(String filePath);
    // Adds or replaces only the named lists from an exportAll()/exportLists() archive
    int importLists(String filePath, const std::vector<String>& listNames);
    void setMaxRecords(int maxRecords);
    void setMaxRecordSize(int maxRecords);
    void setMaxListCount(int maxListCount);
    // Observer notified after every successful write (API and CLI); NULL disables
    void setListener(DBWriteListener* listener);
};

#endif
