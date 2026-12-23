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

// Row ids of lists with cloud backup. Every record of such a list carries a
// number under the reserved key "_idx": unique in the list, never changed
// and never used again. The cloud is told which records an update or delete
// touched by these ids, {"_idx":{"$in":[4,7]}}, so it never has to evaluate
// a selector the way the device does.
//
// The key is internal: it is dropped from documents handed in, from
// query results and from exports. The numbers come from the sync layer (see
// DBWriteListener::nextRowId); without cloud backup nothing is numbered.
//
// A record can lack an id: stored before backup was enabled, imported, or
// restored from a copy that had none. The first update or delete numbers
// all of them; as the cloud does not know those ids that change has no id
// selector, and the sync layer sends a snapshot for it.
#ifndef QUARK_DB_ROW_IDS_H
#define QUARK_DB_ROW_IDS_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include "../utils/db_utils.h"
#include "write_listener.h"

class DBRowIds {
  public:
    // For one write to one list. maxRecordSize: a record an id would make
    // longer than that stays without one, or it could not be read back
    DBRowIds(DBWriteListener* listener, const String& listName, int maxRecordSize);
    // The list is backed up, so its records are numbered
    bool active() const;
    // The document without the reserved key; copied to holder only if it has it
    static JsonObject userFields(JsonObject document, JsonDocument* holder);
    // Copy of a document in the array at the root of rows, numbered as a new
    // record. The document itself if there is nothing to number, null when
    // out of memory
    JsonObject newRecord(JsonObject document, JsonDocument* rows);
    // Record text numbered as a new record
    String newRecord(const String& json);
    // Text replacing the record with this id (0 = it has none)
    String replacement(const String& json, long id);
    // Text of a record the write leaves alone; numbered if it has no id
    String untouched(const String& json, long id);
    // The update or delete matched the record with this id
    void matched(long id);
    // Marks the numbers given out as used; before the records are installed
    void commit();
    // {"_idx":{"$in":[...]}} for the matched records, "" if ids cannot tell
    // the cloud what changed
    String selector() const;
    // Id of a record, 0 if it has none
    static long idOf(JsonVariantConst record);
    static long idOf(const String& json);
  private:
    DBWriteListener* listener;
    String listName;
    size_t maxLength;   // 0 = unlimited
    long next;          // next free number, 0 = not backed up
    int used;
    bool complete;
    String ids;
    bool fits(size_t length) const;
    static String withId(const String& json, long id);
};

#endif
