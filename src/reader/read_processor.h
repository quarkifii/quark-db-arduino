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

// Reader interface. Checks the list name, recovers interrupted rewrites,
// and dispatches reads to either the format-aware streaming reader (plain
// JSON and compact MessagePack lists) or DBTimestampListReader (timestamp
// series lists).
#ifndef QUARK_DB_READ_H
#define QUARK_DB_READ_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include "../utils/db_utils.h"
#include "../filter/filter_processor.h"
#include "list_reader.h"
#include "timestamp_list_reader.h"
#include "../writer/list_writer.h"
#include "../aggregate/aggregate_processor.h"
#include "../cache/cache_manager.h"
#include <vector>

class DBReadProcessor {
  private:
    byte fileMode;
    int chipSelect;
    int maxRecords;
    int maxRecordSize;
    int maxListCount;
    DBUtils* dbUtils; 
    DBFilterProcessor* dbFilter; 
    DBAggregateProcessor* dbAggregate;
    DBTimestampListReader* timestampReader;
    DBCacheManager* cacheManager;
    bool prepareListRead(String* listName);
    bool filterParse(JsonObject rootFilter , JsonVariant jsonLineDocument ,bool isArray);
    int queryJson(String listName, JsonDocument* filterDoc, JsonDocument* resultDocument, int limitRows);
    bool innerObjectParse(JsonPair kvx,JsonVariant jsonCheckObject);
    int queryJsonCount(String listName);
    int exportListRecords(String listName, DBListWriter* writer);
    // exportAll phases
    int measureListSection(DBArchiveEntry* entry);
    bool writeArchiveTable(DBHashPrint* out, std::vector<String>* names, std::vector<uint32_t>* recordCounts, uint32_t* totalRecords);
    bool writeListSection(DBHashPrint* out, String listName, uint32_t expectedRecords);
    bool writeArchiveSections(DBHashPrint* out, std::vector<String>* names, std::vector<uint32_t>* recordCounts);
    bool writeArchiveTrailer(File* out, DBHashPrint* hashed, uint32_t totalRecords);
    int exportArchive(String filePath, std::vector<String>* names);
    int queryAggregate(String listName, JsonDocument* filterDoc, String aggregateElement, String groupByElement, int aggregateType, DBAggregateGroups* groups);
    bool parseAggregateRequest(String selector, String* aggregateElement, int aggregateType, JsonDocument* filterDoc);
  public:
    DBReadProcessor(byte fileMode);
    ~DBReadProcessor();
    DBReadProcessor(const DBReadProcessor&) = delete;
    DBReadProcessor& operator=(const DBReadProcessor&) = delete;
    void setCacheManager(DBCacheManager* cacheManager);
    int getRecordCount(String listName);
    int getRecords(String listName, String selector, JsonDocument* resultDoc , int limitRows);
    int exportList(String listName, String filePath, bool isCompact);
    int exportAll(String filePath);
    // Archive of only the named lists (same format as exportAll)
    int exportLists(String filePath, const std::vector<String>& listNames);
    int getAggregate(String listName, String selector, String element, int aggregateType, double* result);
    int getAggregateByGroup(String listName, String selector, String aggregateElement, String groupByElement, int aggregateType, JsonDocument* resultDoc);
    int getRecordsInRange(String listName, String selector, long long startTime, long long endTime,
                          bool ascending, JsonDocument* resultDoc, int limitRows);
    bool isTimestampList(String listName);
    void setMaxRecords(int maxRecords);
    void setMaxRecordSize(int maxRecords);
    void setMaxListCount(int maxListCount);
    String getListNames();
};

#endif
