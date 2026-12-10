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


// Record readers implementation (see list_reader.h)
#include "list_reader.h"
#include "../utils/format_utils.h"
#include "../utils/memory_utils.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif
#include <stdlib.h>

// ---- DBListReader ----

DBListReader::DBListReader() {
  this->opened = false;
  this->compact = false;
  this->broken = false;
  this->oversized = false;
  this->oom = false;
  this->buffer = NULL;
  this->bufferSize = 0;
}

DBListReader::~DBListReader() {
  close();
}

bool DBListReader::open(String fileName, int maxRecordSize) {
  close();
  file = SPIFFS.open(fileName, "r");
  if (!file) {
    return false;
  }
  // One record buffer for the whole read, sized up front
  size_t planned = DBMemoryUtils::recordBufferSize(file.size(), maxRecordSize);
  compact = DBFormatUtils::readMagic(file, QUARKDB_COMPACT_MAGIC);
  if (compact && planned > 0) {
    buffer = (uint8_t*)malloc(planned);
    if (buffer == NULL) {
      file.close();
      return false;
    }
    bufferSize = planned;
  }
  opened = true;
  broken = false;
  oversized = false;
  oom = false;
  return true;
}

bool DBListReader::isCompact() {
  return compact;
}

int DBListReader::next(JsonDocument* doc, String* rawJson) {
  if (!opened || broken || oom) {
    return QUARKDB_RECORD_END;
  }
  if (!compact) {
    while (file.available()) {
      String jsonString = file.readStringUntil('\n');
      jsonString.trim();
      if (jsonString == "") {
        continue;
      }
      if (!DBMemoryUtils::hasRoomForRecord(jsonString)) {
        oom = true;
        return QUARKDB_RECORD_END;
      }
      if (deserializeJson(*doc, jsonString)) {
        return QUARKDB_RECORD_SKIP;
      }
      if (rawJson != NULL) {
        *rawJson = jsonString;
      }
      return QUARKDB_RECORD_OK;
    }
    return QUARKDB_RECORD_END;
  }
  size_t length = 0;
  int status = DBFormatUtils::readFrame(file, buffer, bufferSize, &length, NULL);
  if (status == QUARKDB_FRAME_EOF) {
    return QUARKDB_RECORD_END;
  }
  if (status == QUARKDB_FRAME_BROKEN) {
    broken = true;
    return QUARKDB_RECORD_END;
  }
  if (status == QUARKDB_FRAME_OVERSIZED) {
    if (!oversized) {
      Serial.println("ERROR:Record of " + String((unsigned long)length) + " bytes is larger than max record size, skipped");
    }
    oversized = true;
    return QUARKDB_RECORD_SKIP;
  }
  if (!DBMemoryUtils::hasRoomForRecord(length)) {
    oom = true;
    return QUARKDB_RECORD_END;
  }
  if (deserializeMsgPack(*doc, (const char*)buffer, length)) {
    return QUARKDB_RECORD_SKIP;
  }
  if (rawJson != NULL) {
    *rawJson = "";
  }
  return QUARKDB_RECORD_OK;
}

bool DBListReader::truncated() {
  return broken;
}

bool DBListReader::skippedOversized() {
  return oversized;
}

bool DBListReader::outOfMemory() {
  return oom;
}

void DBListReader::close() {
  if (opened) {
    file.close();
    opened = false;
  }
  if (buffer != NULL) {
    free(buffer);
    buffer = NULL;
    bufferSize = 0;
  }
}

// ---- DBChunkReader ----

DBChunkReader::DBChunkReader(const uint8_t* data, size_t size, int maxRecordSize, bool framesOnly) {
  this->data = data;
  this->size = size;
  this->offset = 0;
  this->broken = false;
  this->oversized = false;
  this->maxRecordSize = maxRecordSize > 0 ? (size_t)maxRecordSize : 0;
  if (framesOnly) {
    compact = true;
  } else {
    compact = DBFormatUtils::hasMagic(data, size, QUARKDB_COMPACT_MAGIC);
    if (compact) {
      offset = QUARKDB_MAGIC_LEN;
    }
  }
}

bool DBChunkReader::isCompact() {
  return compact;
}

int DBChunkReader::next(JsonDocument* doc) {
  if (broken) {
    return QUARKDB_RECORD_END;
  }
  if (!compact) {
    size_t lineStart = 0;
    size_t length = 0;
    if (!DBFormatUtils::nextLine(data, size, &offset, &lineStart, &length)) {
      return QUARKDB_RECORD_END;
    }
    if (length > maxRecordSize) {
      oversized = true;
      return QUARKDB_RECORD_SKIP;
    }
    if (deserializeJson(*doc, (const char*)data + lineStart, length)) {
      return QUARKDB_RECORD_SKIP;
    }
    return QUARKDB_RECORD_OK;
  }
  const uint8_t* payload = NULL;
  size_t length = 0;
  int status = DBFormatUtils::parseFrame(data, size, &offset, &payload, &length);
  if (status == QUARKDB_FRAME_EOF) {
    return QUARKDB_RECORD_END;
  }
  if (status == QUARKDB_FRAME_BROKEN) {
    broken = true;
    return QUARKDB_RECORD_END;
  }
  if (length > maxRecordSize) {
    oversized = true;
    return QUARKDB_RECORD_SKIP;
  }
  if (deserializeMsgPack(*doc, (const char*)payload, length)) {
    return QUARKDB_RECORD_SKIP;
  }
  return QUARKDB_RECORD_OK;
}

bool DBChunkReader::truncated() {
  return broken;
}

bool DBChunkReader::skippedOversized() {
  return oversized;
}
