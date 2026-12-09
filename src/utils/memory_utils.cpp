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

#include "memory_utils.h"

// Whether `bytes` can be allocated while leaving __QUARKDB_MIN_FREE_HEAP__
// untouched for the core. Checked before every repeated allocation (a
// record document, an aggregate group) so a list that is too big for the
// remaining heap ends in an error instead of an out of memory reboot loop.
// The largest free block is checked too, since a fragmented heap can have
// the total but not the room.
bool DBMemoryUtils::hasHeapRoom(size_t bytes) {
  size_t needed = bytes + __QUARKDB_MIN_FREE_HEAP__;
#if defined (ESP8266)
  return ESP.getFreeHeap() >= needed && ESP.getMaxFreeBlockSize() >= bytes;
#elif defined(ESP32)
  return ESP.getFreeHeap() >= needed && ESP.getMaxAllocHeap() >= bytes;
#else
  (void)needed;
  return true;
#endif
}

// Whether the heap can take the parsed form of one record, checked before
// every JsonDocument a list scan creates. ArduinoJson needs roughly twice
// the text size for the document. A record that does not fit is an error:
// skipping it would silently change the result, and parsing it anyway could
// exhaust the heap and reboot the board.
bool DBMemoryUtils::hasRoomForRecord(const String& jsonString) {
  if (hasHeapRoom(jsonString.length() * 2)) {
    return true;
  }
  Serial.println("ERROR: Not enough free memory to read a record of " + String(jsonString.length()) + " bytes");
  return false;
}

// A json path used as an aggregate or group by element: not empty and not
// longer than __QUARKDB_MAX_PATH_LEN__, so a stray command cannot make the
// navigator churn through an unbounded string on every record
bool DBMemoryUtils::validateJsonPath(const String& path) {
  return path.length() > 0 && path.length() <= __QUARKDB_MAX_PATH_LEN__;
}
