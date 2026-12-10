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

// Reader for timestamp enabled lists: records carry a root "_ts" (epoch
// milliseconds) and the list file is sorted by it, so results come back in
// "_ts" order and can be limited to a time range.
#ifndef QUARK_DB_TIMESTAMP_LIST_READER_H
#define QUARK_DB_TIMESTAMP_LIST_READER_H
#include "base_list_reader.h"

class DBTimestampListReader : public DBBaseListReader {
  public:
    DBTimestampListReader(DBUtils* dbUtils, DBFilterProcessor* dbFilter);
    // A record needs a valid "_ts" and at least one other field
    bool isRecordLine(const String& line, long long* timestamp) override;
    // All matches, ascending by "_ts"
    int getRecords(String listName, JsonObject filter, JsonDocument* result, int limitRows) override;
    // Matches with startTime < "_ts" < endTime, ascending or descending
    int getRecordsInRange(String listName, JsonObject filter, long long startTime, long long endTime,
                          bool ascending, JsonDocument* result, int limitRows);
    // Answered from the state cached in the marker while it matches the
    // list file, otherwise by a scan
    int countRecords(String listName, long long* lastTimestamp) override;
};

#endif
