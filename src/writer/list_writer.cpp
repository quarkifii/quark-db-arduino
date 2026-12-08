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


// Record writers implementation (see list_writer.h)
#include "list_writer.h"
#include "../utils/format_utils.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

// ---- DBListWriter ----

DBListWriter::DBListWriter() {
  this->compact = false;
  this->writeOk = false;
}

DBListWriter::~DBListWriter() {
  if (file) {
    file.close();
  }
}

bool DBListWriter::open(String fileName, bool compact, bool append) {
  file = SPIFFS.open(fileName, append ? "a" : "w");
  if (!file) {
    writeOk = false;
    return false;
  }
  this->compact = compact;
  writeOk = true;
  if (compact && !append) {
    writeOk = file.write(QUARKDB_COMPACT_MAGIC, QUARKDB_MAGIC_LEN) == QUARKDB_MAGIC_LEN;
    if (!writeOk) {
      // Closed here so the caller can remove the half-written file
      file.close();
    }
  }
  return writeOk;
}

bool DBListWriter::isCompact() {
  return compact;
}

bool DBListWriter::writeRecord(JsonVariantConst record) {
  if (!writeOk) {
    return false;
  }
  if (compact) {
    writeOk = DBFormatUtils::writeFrame(file, record);
  } else {
    String jsonString;
    serializeJson(record, jsonString);
    writeOk = file.println(jsonString) == jsonString.length() + 2;
  }
  return writeOk;
}

bool DBListWriter::writeJsonLine(const String& json) {
  if (!writeOk) {
    return false;
  }
  if (compact) {
    JsonDocument doc;
    if (deserializeJson(doc, json)) {
      writeOk = false;
      return false;
    }
    return writeRecord(doc.as<JsonVariantConst>());
  }
  writeOk = file.println(json) == json.length() + 2;
  return writeOk;
}

bool DBListWriter::writeNewline() {
  if (!writeOk || compact) {
    return false;
  }
  writeOk = file.println() == 2;
  return writeOk;
}

bool DBListWriter::close() {
  if (file) {
    file.close();
  }
  return writeOk;
}

// ---- DBHashPrint ----

DBHashPrint::DBHashPrint(Print* target) {
  this->target = target;
  this->hashValue = (uint32_t)QUARKDB_FNV_OFFSET;
}

size_t DBHashPrint::write(uint8_t c) {
  return write(&c, 1);
}

size_t DBHashPrint::write(const uint8_t* buffer, size_t size) {
  size_t written = target->write(buffer, size);
  hashValue = DBFormatUtils::hash(hashValue, buffer, written);
  return written;
}

uint32_t DBHashPrint::hash() {
  return hashValue;
}
