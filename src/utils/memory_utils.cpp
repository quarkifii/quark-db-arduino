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


// Memory utilities implementation (see memory_utils.h)
#include "memory_utils.h"

size_t DBMemoryUtils::getFreeHeap() {
  #if defined (ESP8266) || defined(ESP32)
    return ESP.getFreeHeap();
  #else
    return 0;
  #endif
}

size_t DBMemoryUtils::getLargestFreeBlock() {
  #if defined (ESP8266)
    return ESP.getMaxFreeBlockSize();
  #elif defined(ESP32)
    return ESP.getMaxAllocHeap();
  #else
    return 0;
  #endif
}

size_t DBMemoryUtils::recordBufferSize(size_t fileSize, int maxRecordSize) {
  size_t bufferSize = maxRecordSize > 0 ? (size_t)maxRecordSize : 0;
  if (bufferSize > 0xFFFF) {
    bufferSize = 0xFFFF;
  }
  if (fileSize < bufferSize) {
    bufferSize = fileSize;
  }
  return bufferSize;
}

size_t DBMemoryUtils::heapNeededFor(size_t blockSize, int maxRecordSize) {
  size_t recordSize = maxRecordSize > 0 ? (size_t)maxRecordSize : 0;
  return blockSize + recordSize * __QUARKDB_HEAP_PER_RECORD_BYTE__ + __QUARKDB_HEAP_HEADROOM__;
}

bool DBMemoryUtils::hasHeapFor(size_t blockSize, int maxRecordSize, String fileName) {
  size_t needed = heapNeededFor(blockSize, maxRecordSize);
  size_t freeHeap = getFreeHeap();
  if (getLargestFreeBlock() >= blockSize && freeHeap >= needed) {
    return true;
  }
  Serial.println("ERROR:Not enough memory to load ->" + fileName + " (needs " + String((unsigned long)needed)
                 + " bytes, free " + String((unsigned long)freeHeap) + ")");
  return false;
}
