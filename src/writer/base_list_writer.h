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

// Abstract base writer for line-oriented list kinds (such as timestamp
// lists). Holds shared record line appending, crash-safe list rewrites, and
// selector-based delete/update rewrites.
#ifndef QUARK_DB_BASE_LIST_WRITER_H
#define QUARK_DB_BASE_LIST_WRITER_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include <FS.h>
#include "../utils/db_utils.h"
#include "../filter/filter_processor.h"
#include "../reader/base_list_reader.h"
#include "row_ids.h"

// A record ready to be written: its serialized JSON line and, for timestamp
// lists, the "_ts" value it is ordered by
struct DBRecordLine {
  long long timestamp;
  String json;
};

class DBBaseListWriter {
  public:
    DBBaseListWriter(DBUtils* dbUtils, DBFilterProcessor* dbFilter, DBBaseListReader* reader);
    virtual ~DBBaseListWriter() {}
    void setMaxRecords(int maxRecords);
    // Validates a document for this kind of list and serializes it as a
    // record line. Reports on Serial why a document is refused.
    virtual bool prepareRecord(String listName, JsonObject document, DBRecordLine* record) = 0;
    // Stores prepared records, best effort and within maxRecords. Returns
    // how many were stored.
    virtual int addRecords(String listName, DBRecordLine* records, int count) = 0;
    // Replaces the records matching the selector with the update object.
    // Returns the number of matches, -1 on failure.
    // ids collects the row ids of the matches
    virtual int updateRecords(String listName, JsonDocument* filterDoc, JsonObject* updateObject, DBRowIds* ids) = 0;
    // Removes the records matching the selector. Returns the number of
    // matches, -1 on failure.
    int deleteRecords(String listName, JsonDocument* filterDoc, DBRowIds* ids);
  protected:
    DBUtils* dbUtils;
    DBFilterProcessor* dbFilter;
    DBBaseListReader* reader;
    int maxRecords;
    // The line a matched record is replaced with by rewriteMatches()
    virtual void replacementLine(JsonObject* updateObject, long long lineTimestamp, String* line) = 0;
    int rewriteMatches(String listName, JsonDocument* filterDoc, JsonObject* updateObject, DBRowIds* ids);
    // rowId: id of the last match
    int countMatches(String listName, JsonDocument* filterDoc, long* rowId);
    int appendLines(String listName, const DBRecordLine* records, int count);
    int appendLines(String listName, const DBRecordLine* records, int count, bool needsNewline);
    bool listFileTail(String listName, size_t* fileSize, bool* needsNewline);
    size_t appendedSize(size_t fileSize, bool needsNewline, const DBRecordLine* records, int count);
    int allowedNewRecords(String listName, int existingCount, int wanted);
    bool beginRewrite(String listName, File* dataFile, File* tempFile);
    // newCount/newLast: records and newest "_ts" in the rewritten list, for
    // kinds that keep track of them
    virtual bool commitRewrite(String listName, bool writeOk, bool changed, int newCount, long long newLast);
    static bool writeLine(File& file, const String& line);
};

#endif
