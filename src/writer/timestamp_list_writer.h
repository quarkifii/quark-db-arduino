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

// Writer for timestamp enabled lists. A record must carry a root "_ts"
// (epoch milliseconds) and at least one other field. The list file is kept
// sorted by "_ts" with no two records sharing a "_ts": a record added with a
// stored "_ts" replaces that record.
//
// The record count and the newest "_ts" are cached in the list's marker
// file together with the list file size they belong to (see
// DBUtils::readTimestampState), so the common case, a record newer than
// everything stored, is appended without reading the list file. The cache
// may only ever overstate the list, which keeps a stale cache safe:
//  - before an append it is written with the values the append will reach;
//  - before a rewrite installs its result it is cleared, and written exactly
//    once the new list is in place.
// A cache that is cleared, corrupt or not matching the list file size is
// rebuilt by one scan of the list file.
#ifndef QUARK_DB_TIMESTAMP_LIST_WRITER_H
#define QUARK_DB_TIMESTAMP_LIST_WRITER_H
#include "base_list_writer.h"
#include "write_listener.h"

class DBTimestampListWriter : public DBBaseListWriter {
  public:
    DBTimestampListWriter(DBUtils* dbUtils, DBFilterProcessor* dbFilter, DBBaseListReader* reader);
    // Valid "_ts" plus at least one other field; stored with "_ts" first
    bool prepareRecord(String listName, JsonObject document, DBRecordLine* record) override;
    // Sorts the records, then merges them into the file in one pass
    int addRecords(String listName, DBRecordLine* records, int count) override;
    int addRecords(String listName, DBRecordLine* records, int count, DBWriteListener* listener, int maxRecordSize = 0);
    // Without "_ts" every match keeps its own "_ts"; with "_ts" the single
    // match moves to it
    int updateRecords(String listName, JsonDocument* filterDoc, JsonObject* updateObject, DBRowIds* ids) override;
  protected:
    void replacementLine(JsonObject* updateObject, long long lineTimestamp, String* line) override;
    bool commitRewrite(String listName, bool writeOk, bool changed, int newCount, long long newLast) override;
  private:
    bool hasFieldsBesidesTimestamp(JsonObject document);
    bool listState(String listName, int* count, long long* lastTimestamp, size_t* fileSize, bool* needsNewline);
    void sortAndDeduplicate(DBRecordLine* records, int* count);
    int mergeRecords(String listName, DBRecordLine* records, int count, DBWriteListener* listener);
    int moveMatch(String listName, JsonDocument* filterDoc, const DBRecordLine& record, DBRowIds* ids);
};

#endif
