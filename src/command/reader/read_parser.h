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

// Command line parser for the read commands: find(..) with its optional
// .aggregate(..).groupBy(..) chain, and count()
#ifndef QUARK_DB_READ_PARSER_H
#define QUARK_DB_READ_PARSER_H
#include "../../reader/read_processor.h"
#include "../../cache/cache_manager.h"
#include "../../utils/db_utils.h"
#include <Arduino.h>

class ReadCommandParser {
  private:
    int maxRecords;
    int maxRecordSize;
    DBUtils* dbUtils;
    DBReadProcessor* readProcessor;
    DBCacheManager* cacheManager;
    String cacheTag(String listName);
    String processGet(String listName , String filter);
    String processGetRange(String listName , String filter, long long startTime, long long endTime, bool ascending);
    String processRangeChain(String listName , String filter, String chain);
    String processAggregateChain(String listName , String filter, String chain);
    String processAggregate(String listName , String filter, String element, int aggregateType);
    String processAggregateByGroup(String listName , String filter, String element, String groupByElement, int aggregateType);
    String recordsRetrievedMessage(int total);
  public:
    ReadCommandParser();
    ~ReadCommandParser();
    ReadCommandParser(const ReadCommandParser&) = delete;
    ReadCommandParser& operator=(const ReadCommandParser&) = delete;
    void init(DBReadProcessor* readProcessor, DBCacheManager* cacheManager = NULL);
    String processFind(String listName , String command);
    String processGetCount(String listName);
    String processExportList(String command);
    String processExportAll(String command);
    void setMaxRecords(int maxRecords);
    void setMaxRecordSize(int maxRecordSize);
};

#endif
