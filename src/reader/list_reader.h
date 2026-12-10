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


// Record readers: DBListReader streams the records of a list file (either
// format) one at a time through a fixed buffer; DBChunkReader reads them
// from a block of memory loaded by an import. The formats themselves are
// in utils/format_utils.h.
#ifndef QUARK_DB_LIST_READER_H
#define QUARK_DB_LIST_READER_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include <FS.h>
#include "../utils/format_utils.h"

// Result of next()
#define QUARKDB_RECORD_OK 1
#define QUARKDB_RECORD_SKIP 0
#define QUARKDB_RECORD_END -1

// Reads records from a list file in either format. The one record buffer
// is allocated at open(), sized min(file size, maxRecordSize), and never
// grown: a frame longer than it is read through and skipped.
class DBListReader {
  private:
    File file;
    bool opened;
    bool compact;
    bool broken;
    bool oversized;
    bool oom;
    uint8_t* buffer;
    size_t bufferSize;
  public:
    DBListReader();
    ~DBListReader();
    bool open(String fileName, int maxRecordSize);
    bool isCompact();
    // Next record into *doc. Returns QUARKDB_RECORD_OK, QUARKDB_RECORD_SKIP for
    // a corrupt or oversized record, or QUARKDB_RECORD_END when there are no
    // more (or when outOfMemory() stopped the scan). For JSON lists *rawJson
    // (when given) receives the original line.
    int next(JsonDocument* doc, String* rawJson);
    // True when reading stopped at an incomplete frame (compact lists only)
    bool truncated();
    // True when a frame longer than maxRecordSize was skipped
    bool skippedOversized();
    // True when reading stopped because the heap had no room for a record
    bool outOfMemory();
    void close();
};

// Reads records from a block of memory: a whole list file in either format
// (importList) or one archive section of frames (importAll)
class DBChunkReader {
  private:
    const uint8_t* data;
    size_t size;
    size_t offset;
    bool compact;
    bool broken;
    bool oversized;
    size_t maxRecordSize;
  public:
    // framesOnly: the block holds frames without a list header (an archive
    // section); otherwise the format is detected from the block's header
    DBChunkReader(const uint8_t* data, size_t size, int maxRecordSize, bool framesOnly);
    bool isCompact();
    // Next record into *doc: QUARKDB_RECORD_OK, QUARKDB_RECORD_SKIP for a
    // record that is corrupt or larger than maxRecordSize, QUARKDB_RECORD_END
    int next(JsonDocument* doc);
    // True when reading stopped at an incomplete frame
    bool truncated();
    // True when a record larger than maxRecordSize was skipped
    bool skippedOversized();
};

#endif
