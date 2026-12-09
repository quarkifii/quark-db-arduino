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

// Resource limit helpers: heap headroom checks and input size limits that
// keep a command from running the board out of memory
#ifndef QUARK_DB_MEMORY_UTIL_H
#define QUARK_DB_MEMORY_UTIL_H
// Longest json path accepted for an aggregate or group by element
#define __QUARKDB_MAX_PATH_LEN__  64
// Heap that must stay free for the core (WiFi, TCP, Serial) after any
// allocation QuarkDB makes; below it the operation is refused, not attempted
#define __QUARKDB_MIN_FREE_HEAP__  4096

#include <Arduino.h>

class DBMemoryUtils {
  public:
    static bool hasHeapRoom(size_t bytes);
    static bool hasRoomForRecord(const String& jsonString);
    static bool validateJsonPath(const String& path);
};

#endif
