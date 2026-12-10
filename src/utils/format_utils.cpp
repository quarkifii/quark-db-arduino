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


// Format utilities implementation (see format_utils.h)
#include "format_utils.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif
#include <ctype.h>
#include <string.h>

const uint8_t QUARKDB_COMPACT_MAGIC[QUARKDB_MAGIC_LEN] = {0xC1, 'Q', 'D', 'B', 'C', 0x01};
const uint8_t QUARKDB_ARCHIVE_MAGIC[QUARKDB_MAGIC_LEN] = {0xC1, 'Q', 'D', 'B', 'A', 0x01};

// ---- bytes ----

// FNV-1a, 32 bit
uint32_t DBFormatUtils::hash(uint32_t hash, const uint8_t* data, size_t length) {
  for (size_t i = 0; i < length; i++) {
    hash ^= data[i];
    hash *= (uint32_t)QUARKDB_FNV_PRIME;
  }
  return hash;
}

uint32_t DBFormatUtils::readU32(const uint8_t* bytes) {
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

void DBFormatUtils::writeU32(uint8_t* bytes, uint32_t value) {
  bytes[0] = (uint8_t)(value & 0xFF);
  bytes[1] = (uint8_t)((value >> 8) & 0xFF);
  bytes[2] = (uint8_t)((value >> 16) & 0xFF);
  bytes[3] = (uint8_t)((value >> 24) & 0xFF);
}

bool DBFormatUtils::readBytes(Stream& in, uint8_t* buffer, size_t length, uint32_t* hashValue) {
  if (length == 0) {
    return true;
  }
  if (in.readBytes((char*)buffer, length) != length) {
    return false;
  }
  if (hashValue != NULL) {
    *hashValue = hash(*hashValue, buffer, length);
  }
  return true;
}

bool DBFormatUtils::readMagic(File& file, const uint8_t* magic) {
  size_t fileSize = file.size();
  if (fileSize < QUARKDB_MAGIC_LEN) {
    return false;
  }
  uint8_t head[QUARKDB_MAGIC_LEN];
  if (!file.seek(0) || file.readBytes((char*)head, QUARKDB_MAGIC_LEN) != QUARKDB_MAGIC_LEN) {
    file.seek(0);
    return false;
  }
  if (memcmp(head, magic, QUARKDB_MAGIC_LEN) != 0) {
    file.seek(0);
    return false;
  }
  return true;
}

bool DBFormatUtils::hasMagic(const uint8_t* data, size_t size, const uint8_t* magic) {
  return size >= QUARKDB_MAGIC_LEN && memcmp(data, magic, QUARKDB_MAGIC_LEN) == 0;
}

// ---- record frames ----

int DBFormatUtils::readFrame(Stream& in, uint8_t* buffer, size_t bufferSize, size_t* length, uint32_t* hash) {
  if (in.available() <= 0) {
    return QUARKDB_FRAME_EOF;
  }
  uint8_t head[2];
  if (!readBytes(in, head, 2, hash)) {
    return QUARKDB_FRAME_BROKEN;
  }
  size_t frameLength = (size_t)head[0] | ((size_t)head[1] << 8);
  if (frameLength == 0) {
    return QUARKDB_FRAME_BROKEN;
  }
  bool fits = frameLength <= bufferSize;
  if (fits) {
    if (!readBytes(in, buffer, frameLength, hash)) {
      return QUARKDB_FRAME_BROKEN;
    }
  } else {
    // Too long for the buffer: read it through in pieces that fit (or, with
    // no buffer at all, byte by byte) without keeping it
    uint8_t scratch[1];
    uint8_t* piece = bufferSize > 0 ? buffer : scratch;
    size_t pieceSize = bufferSize > 0 ? bufferSize : 1;
    size_t remaining = frameLength;
    while (remaining > 0) {
      size_t chunk = remaining < pieceSize ? remaining : pieceSize;
      if (!readBytes(in, piece, chunk, hash)) {
        return QUARKDB_FRAME_BROKEN;
      }
      remaining -= chunk;
    }
  }
  uint8_t tail[2];
  if (!readBytes(in, tail, 2, hash) || tail[0] != head[0] || tail[1] != head[1]) {
    return QUARKDB_FRAME_BROKEN;
  }
  *length = frameLength;
  return fits ? QUARKDB_FRAME_OK : QUARKDB_FRAME_OVERSIZED;
}

int DBFormatUtils::parseFrame(const uint8_t* data, size_t size, size_t* offset, const uint8_t** payload, size_t* length) {
  size_t at = *offset;
  if (at >= size) {
    return QUARKDB_FRAME_EOF;
  }
  if (size - at < 4) {
    return QUARKDB_FRAME_BROKEN;
  }
  size_t frameLength = (size_t)data[at] | ((size_t)data[at + 1] << 8);
  if (frameLength == 0 || size - at < 4 + frameLength) {
    return QUARKDB_FRAME_BROKEN;
  }
  const uint8_t* tail = data + at + 2 + frameLength;
  if (tail[0] != data[at] || tail[1] != data[at + 1]) {
    return QUARKDB_FRAME_BROKEN;
  }
  *payload = data + at + 2;
  *length = frameLength;
  *offset = at + 4 + frameLength;
  return QUARKDB_FRAME_OK;
}

bool DBFormatUtils::writeFrame(Print& out, JsonVariantConst record) {
  size_t frameLength = measureMsgPack(record);
  if (frameLength == 0 || frameLength > QUARKDB_FRAME_MAX_LEN) {
    return false;
  }
  uint8_t len[2] = {(uint8_t)(frameLength & 0xFF), (uint8_t)((frameLength >> 8) & 0xFF)};
  if (out.write(len, 2) != 2) {
    return false;
  }
  if (serializeMsgPack(record, out) != frameLength) {
    return false;
  }
  return out.write(len, 2) == 2;
}

size_t DBFormatUtils::frameSize(JsonVariantConst record) {
  size_t frameLength = measureMsgPack(record);
  if (frameLength == 0 || frameLength > QUARKDB_FRAME_MAX_LEN) {
    return 0;
  }
  return 4 + frameLength;
}

// The last frame is complete when its trailing length points back at an
// identical leading length and, when the payload fits in the buffer, the
// bytes in between are valid MessagePack.
bool DBFormatUtils::lastFrameIntact(File& file, uint8_t* buffer, size_t bufferSize) {
  size_t fileSize = file.size();
  if (fileSize == QUARKDB_MAGIC_LEN) {
    return true;
  }
  if (fileSize < QUARKDB_MAGIC_LEN + 5) {
    return false;
  }
  uint8_t tail[2];
  if (!file.seek(fileSize - 2) || file.readBytes((char*)tail, 2) != 2) {
    return false;
  }
  size_t frameLength = (size_t)tail[0] | ((size_t)tail[1] << 8);
  if (frameLength == 0 || fileSize < QUARKDB_MAGIC_LEN + 4 + frameLength) {
    return false;
  }
  size_t frameStart = fileSize - 4 - frameLength;
  uint8_t head[2];
  if (!file.seek(frameStart) || file.readBytes((char*)head, 2) != 2) {
    return false;
  }
  if (head[0] != tail[0] || head[1] != tail[1]) {
    return false;
  }
  if (buffer == NULL || frameLength > bufferSize) {
    return true;
  }
  if (file.readBytes((char*)buffer, frameLength) != frameLength) {
    return false;
  }
  JsonDocument doc;
  return !deserializeMsgPack(doc, (const char*)buffer, frameLength);
}

// ---- JSON lines ----

bool DBFormatUtils::nextLine(const uint8_t* data, size_t size, size_t* offset, size_t* lineStart, size_t* lineLength) {
  while (*offset < size) {
    size_t start = *offset;
    while (*offset < size && data[*offset] != '\n') {
      (*offset)++;
    }
    size_t end = *offset;
    if (*offset < size) {
      (*offset)++;  // the newline
    }
    while (start < end && isspace(data[start])) {
      start++;
    }
    while (end > start && isspace(data[end - 1])) {
      end--;
    }
    if (end == start) {
      continue;
    }
    *lineStart = start;
    *lineLength = end - start;
    return true;
  }
  return false;
}

// ---- archive table ----

uint32_t DBFormatUtils::archiveEntryOffset(size_t index) {
  return QUARKDB_ARCHIVE_TABLE_OFFSET + (uint32_t)index * QUARKDB_ARCHIVE_ENTRY_LEN;
}

uint32_t DBFormatUtils::archiveSectionsOffset(size_t listCount) {
  return archiveEntryOffset(listCount);
}

bool DBFormatUtils::writeArchiveEntry(Print& out, const DBArchiveEntry* entry) {
  uint8_t bytes[QUARKDB_ARCHIVE_ENTRY_LEN];
  memset(bytes, 0, sizeof(bytes));
  size_t nameLength = entry->name.length();
  if (nameLength == 0 || nameLength > QUARKDB_ARCHIVE_NAME_LEN) {
    return false;
  }
  bytes[0] = (uint8_t)nameLength;
  memcpy(bytes + 1, entry->name.c_str(), nameLength);
  bytes[1 + QUARKDB_ARCHIVE_NAME_LEN] = (entry->compact ? QUARKDB_ARCHIVE_FLAG_COMPACT : 0)
                                      | (entry->timestamp ? QUARKDB_ARCHIVE_FLAG_TIMESTAMP : 0);
  writeU32(bytes + 14, entry->start);
  writeU32(bytes + 18, entry->end);
  writeU32(bytes + 22, entry->recordCount);
  return out.write(bytes, sizeof(bytes)) == sizeof(bytes);
}

bool DBFormatUtils::readArchiveEntry(Stream& in, DBArchiveEntry* entry, uint32_t* hash) {
  uint8_t bytes[QUARKDB_ARCHIVE_ENTRY_LEN];
  if (!readBytes(in, bytes, sizeof(bytes), hash)) {
    return false;
  }
  size_t nameLength = bytes[0];
  if (nameLength == 0 || nameLength > QUARKDB_ARCHIVE_NAME_LEN) {
    return false;
  }
  char name[QUARKDB_ARCHIVE_NAME_LEN + 1];
  memcpy(name, bytes + 1, nameLength);
  name[nameLength] = 0;
  entry->name = String(name);
  entry->compact = (bytes[1 + QUARKDB_ARCHIVE_NAME_LEN] & QUARKDB_ARCHIVE_FLAG_COMPACT) != 0;
  entry->timestamp = (bytes[1 + QUARKDB_ARCHIVE_NAME_LEN] & QUARKDB_ARCHIVE_FLAG_TIMESTAMP) != 0;
  entry->start = readU32(bytes + 14);
  entry->end = readU32(bytes + 18);
  entry->recordCount = readU32(bytes + 22);
  return true;
}

bool DBFormatUtils::readArchiveEntryAt(File& file, size_t index, DBArchiveEntry* entry) {
  if (!file.seek(archiveEntryOffset(index))) {
    return false;
  }
  return readArchiveEntry(file, entry, NULL);
}
