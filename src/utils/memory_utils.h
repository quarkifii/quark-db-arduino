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


// Memory utilities: heap planning for the operations that load data into
// memory (importList loads a whole file, importAll one list section of an
// archive at a time). Before such a block is allocated the free heap is
// checked against what the import needs: the block itself, the parsed
// JsonDocument of one record (ArduinoJson needs roughly twice the
// serialized size, bounded by the max record size) and a headroom that
// stays free for the sketch and the network stack. On a microcontroller a
// failed malloc() does not return NULL but crashes, so this check replaces
// relying on it. Both figures can be overridden with build flags.
#ifndef QUARK_DB_MEMORY_UTILS_H
#define QUARK_DB_MEMORY_UTILS_H
#include <Arduino.h>

#ifndef __QUARKDB_HEAP_HEADROOM__
#define __QUARKDB_HEAP_HEADROOM__  8192
#endif
#ifndef __QUARKDB_HEAP_PER_RECORD_BYTE__
#define __QUARKDB_HEAP_PER_RECORD_BYTE__  2
#endif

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
};

#endif
