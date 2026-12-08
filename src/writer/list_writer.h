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


// Record writers: DBListWriter writes records to a list file in either
// format; DBHashPrint forwards writes to another Print while hashing them,
// used to checksum an archive as it is written. The formats themselves are
// in utils/format_utils.h.
#ifndef QUARK_DB_LIST_WRITER_H
#define QUARK_DB_LIST_WRITER_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include <FS.h>
#include "../utils/format_utils.h"

// Writes records to a list file in either format
class DBListWriter {
  private:
    File file;
    bool compact;
    bool writeOk;
  public:
    DBListWriter();
    ~DBListWriter();
    bool open(String fileName, bool compact, bool append);
    bool isCompact();
    bool writeRecord(JsonVariantConst record);
    bool writeJsonLine(const String& json);
    bool writeNewline();
    // Closes the file; false if any write failed
    bool close();
};

// Print that forwards to another Print and keeps an FNV-1a hash of the bytes
class DBHashPrint : public Print {
  private:
    Print* target;
    uint32_t hashValue;
  public:
    DBHashPrint(Print* target);
    size_t write(uint8_t c) override;
    size_t write(const uint8_t* buffer, size_t size) override;
    using Print::write;
    uint32_t hash();
};

#endif
