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


// Format utilities: the on-disk formats of QuarkDB list files and export
// archives, and the functions that read, write and traverse them. Nothing
// here opens files or allocates memory; the readers (reader/list_reader.h)
// and writers (writer/list_writer.h) build on these.
//
// A list file holds its records in one of two formats:
//
//  JSON (default, backward compatible): one JSON document per line,
//  terminated by "\r\n". The file has no header.
//
//  Compact: a 6 byte header followed by one frame per record:
//      [header 0xC1 'Q' 'D' 'B' 'C' 0x01]
//      [uint16 len LE][len bytes of MessagePack][uint16 len LE]   (repeated)
//  Records are MessagePack encoded with ArduinoJson's serializeMsgPack().
//  The trailing length lets addRecord() check in O(1) that the last frame
//  is complete, the same way the JSON format checks for a trailing newline.
//  0xC1 is the byte MessagePack never uses, so a compact file can never be
//  mistaken for JSON or for a raw MessagePack stream.
//
// An export archive (exportAll/importAll) holds every list in one file.
// It starts with a table of contents giving the byte range of every list,
// so importAll() can load one list's bytes at a time:
//      [header 0xC1 'Q' 'D' 'B' 'A' 0x01]
//      [uint16 listCount LE]
//      listCount entries of 26 bytes:
//        [uint8 nameLen][12 bytes name, zero padded][uint8 flags]
//        [uint32 start LE][uint32 end LE][uint32 recordCount LE]
//      one section per list, at [start, end): its records as
//        [uint16 len][MessagePack][uint16 len] frames, back to back
//      'E' [uint32 recordCount LE][uint32 fnv1a LE]   trailer
//  Records are always MessagePack in the archive; flags bit 0 remembers
//  whether the list itself was compact so importAll() recreates it the same
//  way. Sections are contiguous and in table order, the first one starts
//  right after the table. The checksum is FNV-1a over every byte after the
//  header up to and including the trailer's recordCount, so a truncated or
//  corrupted archive is rejected before any list is touched.
#ifndef QUARK_DB_FORMAT_UTILS_H
#define QUARK_DB_FORMAT_UTILS_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include <FS.h>

#define QUARKDB_MAGIC_LEN 6
#define QUARKDB_FRAME_MAX_LEN 0xFFFF

#define QUARKDB_ARCHIVE_END 'E'
#define QUARKDB_ARCHIVE_FLAG_COMPACT 0x01
#define QUARKDB_ARCHIVE_FLAG_TIMESTAMP 0x02
#define QUARKDB_ARCHIVE_NAME_LEN 12
#define QUARKDB_ARCHIVE_ENTRY_LEN 26
#define QUARKDB_ARCHIVE_TABLE_OFFSET (QUARKDB_MAGIC_LEN + 2)
#define QUARKDB_ARCHIVE_TRAILER_LEN 9
// Hard limit on the lists one archive can bundle, and so on the lists the
// DB may hold (QuarkDB::setMaxListCount() is capped at it). Kept well above
// what SPIFFS can hold but bounded, so the table size and the offsets can
// never overflow.
#define __QUARKDB_MAX_EXPORT_LISTS__ 1000
#define QUARKDB_FNV_OFFSET 0x811C9DC5UL
#define QUARKDB_FNV_PRIME 0x01000193UL

// Result of readFrame() / parseFrame()
#define QUARKDB_FRAME_OK 1
#define QUARKDB_FRAME_EOF 0
#define QUARKDB_FRAME_BROKEN -1
#define QUARKDB_FRAME_OVERSIZED 2

extern const uint8_t QUARKDB_COMPACT_MAGIC[QUARKDB_MAGIC_LEN];
extern const uint8_t QUARKDB_ARCHIVE_MAGIC[QUARKDB_MAGIC_LEN];

// One table of contents entry of an archive
struct DBArchiveEntry {
  String name;
  bool compact = false;
  bool timestamp = false;
  uint32_t start = 0;
  uint32_t end = 0;
  uint32_t recordCount = 0;
};

class DBFormatUtils {
  public:
    // ---- bytes ----
    static uint32_t hash(uint32_t hash, const uint8_t* data, size_t length);
    static uint32_t readU32(const uint8_t* bytes);
    static void writeU32(uint8_t* bytes, uint32_t value);
    // Reads exactly length bytes; updates *hash when given
    static bool readBytes(Stream& in, uint8_t* buffer, size_t length, uint32_t* hash);
    // Reads the next 6 bytes and compares them to magic. The position is left
    // after the magic on a match, otherwise it is rewound to 0.
    static bool readMagic(File& file, const uint8_t* magic);
    static bool hasMagic(const uint8_t* data, size_t size, const uint8_t* magic);

    // ---- record frames ----
    // Reads one [len][payload][len] frame from a stream into buffer. A frame
    // longer than bufferSize is read through and discarded
    // (QUARKDB_FRAME_OVERSIZED), so the frames behind it stay reachable.
    static int readFrame(Stream& in, uint8_t* buffer, size_t bufferSize, size_t* length, uint32_t* hash);
    // Steps over one frame in memory starting at *offset; on success *offset
    // is moved past it and *payload/*length describe the record bytes
    static int parseFrame(const uint8_t* data, size_t size, size_t* offset, const uint8_t** payload, size_t* length);
    // Writes one record as a [len][MessagePack][len] frame
    static bool writeFrame(Print& out, JsonVariantConst record);
    // Bytes a record takes as a frame, or 0 if it cannot be framed
    static size_t frameSize(JsonVariantConst record);
    // True when a compact list file ends with a complete frame (or has none).
    // The payload is parsed as well when it fits in buffer.
    static bool lastFrameIntact(File& file, uint8_t* buffer, size_t bufferSize);

    // ---- JSON lines ----
    // Steps over one line in memory starting at *offset; returns false at
    // the end. Blank lines are skipped; *lineStart/*lineLength exclude the
    // surrounding whitespace.
    static bool nextLine(const uint8_t* data, size_t size, size_t* offset, size_t* lineStart, size_t* lineLength);

    // ---- archive table ----
    static uint32_t archiveEntryOffset(size_t index);
    static uint32_t archiveSectionsOffset(size_t listCount);
    static bool writeArchiveEntry(Print& out, const DBArchiveEntry* entry);
    static bool readArchiveEntry(Stream& in, DBArchiveEntry* entry, uint32_t* hash);
    // Reads the entry at index from anywhere in the file (no hashing)
    static bool readArchiveEntryAt(File& file, size_t index, DBArchiveEntry* entry);
};

#endif
