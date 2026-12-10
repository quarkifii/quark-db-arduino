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

// Memory utilities and resource limit helpers:
// - Heap planning for operations that load data into memory (importList
//   loads a whole file, importAll one list section of an archive at a time).
// - Per-record / per-group heap headroom checks and JSON path length limits
//   that keep a scan or aggregate command from running the board out of memory.
#ifndef QUARK_DB_MEMORY_UTILS_H
#define QUARK_DB_MEMORY_UTILS_H
#include <Arduino.h>

#ifndef __QUARKDB_HEAP_HEADROOM__
#define __QUARKDB_HEAP_HEADROOM__  8192
#endif
#ifndef __QUARKDB_HEAP_PER_RECORD_BYTE__
#define __QUARKDB_HEAP_PER_RECORD_BYTE__  2
#endif
// Longest json path accepted for an aggregate or group by element
#define __QUARKDB_MAX_JSON_PATH_LEN__  64
// Heap that must stay free for the core (WiFi, TCP, Serial) after any
// allocation QuarkDB makes during a scan or aggregate; below it the
// operation is refused, not attempted
#define __QUARKDB_MIN_FREE_HEAP__  4096

class DBMemoryUtils {
  public:
    // Total free heap in bytes
    static size_t getFreeHeap();
    // Largest single block that can still be allocated
    static size_t getLargestFreeBlock();
    // Size of the buffer a streaming read needs to hold one record of a
    // file: no record can be longer than the file, and none longer than the
    // max record size (capped at what a frame can hold)
    static size_t recordBufferSize(size_t fileSize, int maxRecordSize);
    // Heap an import needs to load a block of blockSize bytes and parse its
    // records one at a time
    static size_t heapNeededFor(size_t blockSize, int maxRecordSize);
    // Decides up front whether that block can be loaded: it must fit in one
    // free block and the whole need must fit in the free heap. Prints an
    // error naming fileName when it cannot.
    static bool hasHeapFor(size_t blockSize, int maxRecordSize, String fileName);
    // Per-allocation heap headroom checks and path validation
    static bool hasHeapRoom(size_t bytes);
    static bool hasRoomForRecord(size_t recordBytes);
    static bool hasRoomForRecord(const String& jsonString);
    static bool validateJsonPath(const String& path);
};

#endif
