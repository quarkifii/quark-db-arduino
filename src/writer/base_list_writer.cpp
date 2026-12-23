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

// Shared line-oriented list writer implementation (see base_list_writer.h).
#include "base_list_writer.h"
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

DBBaseListWriter::DBBaseListWriter(DBUtils* dbUtils, DBFilterProcessor* dbFilter, DBBaseListReader* reader) {
  this->dbUtils = dbUtils;
  this->dbFilter = dbFilter;
  this->reader = reader;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
}

void DBBaseListWriter::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
}

// Writes one record line; true when it was written completely
bool DBBaseListWriter::writeLine(File& file, const String& line) {
  return file.println(line) == line.length() + 2;
}

int DBBaseListWriter::deleteRecords(String listName, JsonDocument* filterDoc, DBRowIds* ids) {
  return rewriteMatches(listName, filterDoc, NULL, ids);
}

// Number of records matching the selector; -1 on a read error
int DBBaseListWriter::countMatches(String listName, JsonDocument* filterDoc, long* rowId) {
  File dataFile = SPIFFS.open(dbUtils->getListFileName(listName), "r");
  if (!dataFile) {
    Serial.println("Error opening file for reading");
    return -1;
  }
  JsonObject filter = filterDoc->as<JsonObject>();
  int matchCount = 0;
  String line;
  while (reader->nextRecordLine(dataFile, &line, NULL, NULL)) {
    if (reader->matches(filter, line)) {
      matchCount++;
      *rowId = DBRowIds::idOf(line);
    }
  }
  dataFile.close();
  return matchCount;
}

// How many new records the list can still take: maxRecords minus what it
// holds. Reports the ones that do not fit.
int DBBaseListWriter::allowedNewRecords(String listName, int existingCount, int wanted) {
  int allowed = maxRecords - existingCount;
  if (allowed < 0) {
    allowed = 0;
  }
  if (wanted > allowed) {
    Serial.println("ERROR:List full, max records " + String(maxRecords) + " ->" + listName + ", skipping " + String(wanted - allowed));
    return allowed;
  }
  return wanted;
}

// Size of the list file and whether its last line lacks a newline (a power
// loss during an earlier append can leave a partial last line). False when
// the file cannot be opened.
bool DBBaseListWriter::listFileTail(String listName, size_t* fileSize, bool* needsNewline) {
  File file = SPIFFS.open(dbUtils->getListFileName(listName), "r");
  if (!file) {
    Serial.println("Error opening file for reading");
    return false;
  }
  *fileSize = file.size();
  *needsNewline = false;
  if (*fileSize > 0 && file.seek(*fileSize - 1)) {
    *needsNewline = file.read() != '\n';
  }
  file.close();
  return true;
}

// Size the list file will have once the records are appended to it
size_t DBBaseListWriter::appendedSize(size_t fileSize, bool needsNewline, const DBRecordLine* records, int count) {
  size_t size = fileSize + (needsNewline ? 2 : 0);
  for (int i = 0; i < count; i++) {
    size += records[i].json.length() + 2;
  }
  return size;
}

// Appends record lines to the list file. Returns how many were written
// completely; stops at the first failure.
int DBBaseListWriter::appendLines(String listName, const DBRecordLine* records, int count) {
  if (count <= 0) {
    return 0;
  }
  size_t fileSize = 0;
  bool needsNewline = false;
  if (!listFileTail(listName, &fileSize, &needsNewline)) {
    return 0;
  }
  return appendLines(listName, records, count, needsNewline);
}

// Same, for a caller that already looked at the file tail (listFileTail())
int DBBaseListWriter::appendLines(String listName, const DBRecordLine* records, int count, bool needsNewline) {
  if (count <= 0) {
    return 0;
  }
  // Terminate a partial last line so this record starts on its own line
  File file = SPIFFS.open(dbUtils->getListFileName(listName), "a");
  if (!file) {
    Serial.println("Error opening file for writing");
    return 0;
  }
  bool writeOk = true;
  if (needsNewline) {
    writeOk = file.println() == 2;
  }
  int written = 0;
  while (writeOk && written < count) {
    writeOk = writeLine(file, records[written].json);
    if (writeOk) {
      Serial.println("writing record " + records[written].json);
      written++;
    }
  }
  file.close();
  return written;
}

// Opens the list for reading and its ".tmp" file for writing the rewritten
// contents. Both are closed by the caller before commitRewrite().
bool DBBaseListWriter::beginRewrite(String listName, File* dataFile, File* tempFile) {
  *dataFile = SPIFFS.open(dbUtils->getListFileName(listName), "r");
  if (!*dataFile) {
    Serial.println("Error opening file for reading");
    return false;
  }
  *tempFile = SPIFFS.open(dbUtils->getTempFileName(listName), "w");
  if (!*tempFile) {
    Serial.println("Error opening file for writing");
    dataFile->close();
    return false;
  }
  return true;
}

// Ends a rewrite. The ".tmp" file is discarded when the write failed or
// nothing changed (no flash write for nothing). Otherwise it is renamed to
// ".new", marking it complete, and installed as the list, so a power loss
// never leaves the list truncated (see DBUtils::recoverList). Returns false
// when the list could not be replaced.
bool DBBaseListWriter::commitRewrite(String listName, bool writeOk, bool changed, int /*newCount*/, long long /*newLast*/) {
  String tempFileName = dbUtils->getTempFileName(listName);
  if (!writeOk) {
    Serial.println("Error writing file ->" + tempFileName);
    SPIFFS.remove(tempFileName);
    return false;
  }
  if (!changed) {
    SPIFFS.remove(tempFileName);
    return true;
  }
  // From here a power loss rolls forward
  if (!SPIFFS.rename(tempFileName, dbUtils->getNewFileName(listName))) {
    Serial.println("Error writing file ->" + tempFileName);
    SPIFFS.remove(tempFileName);
    return false;
  }
  if (!dbUtils->installNewFile(listName)) {
    // The ".new" file is kept so recoverList() can install it later
    Serial.println("Error replacing list ->" + listName);
    return false;
  }
  return true;
}

// Rewrites the list with the records matching the selector removed
// (updateObject NULL) or replaced by the line replacementLine() gives.
// Other records keep their place; lines that are not valid records are
// dropped. Returns the number of matches, -1 on failure.
int DBBaseListWriter::rewriteMatches(String listName, JsonDocument* filterDoc, JsonObject* updateObject, DBRowIds* ids) {
  File dataFile;
  File tempFile;
  if (!beginRewrite(listName, &dataFile, &tempFile)) {
    return -1;
  }
  JsonObject filter = filterDoc->as<JsonObject>();
  int matchCount = 0;
  int kept = 0;
  long long lastKept = QUARKDB_TS_OPEN_START;
  bool writeOk = true;
  String line;
  long long timestamp = QUARKDB_TS_OPEN_START;
  while (writeOk && reader->nextRecordLine(dataFile, &line, &timestamp, NULL)) {
    long id = DBRowIds::idOf(line);
    if (reader->matches(filter, line)) {
      matchCount++;
      ids->matched(id);
      if (updateObject == NULL) {
        continue;
      }
      String replaced;
      replacementLine(updateObject, timestamp, &replaced);
      line = ids->replacement(replaced, id);
      Serial.println(" updating object" + String(matchCount));
    } else {
      line = ids->untouched(line, id);
    }
    writeOk = writeLine(tempFile, line);
    kept++;
    lastKept = timestamp;
  }
  dataFile.close();
  tempFile.close();
  if (matchCount > 0) {
    ids->commit();
  }
  if (!commitRewrite(listName, writeOk, matchCount > 0, kept, lastKept)) {
    return -1;
  }
  return matchCount;
}
