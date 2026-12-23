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

// Timestamp list writer implementation
#include "timestamp_list_writer.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif
#include <vector>

DBTimestampListWriter::DBTimestampListWriter(DBUtils* dbUtils, DBFilterProcessor* dbFilter, DBBaseListReader* reader)
    : DBBaseListWriter(dbUtils, dbFilter, reader) {
}

// A record holding nothing but its "_ts" carries no data and is refused
bool DBTimestampListWriter::hasFieldsBesidesTimestamp(JsonObject document) {
  for (JsonPair kv : document) {
    if (strcmp(kv.key().c_str(), __QUARKDB_TS_KEY__) != 0) {
      return true;
    }
  }
  return false;
}

bool DBTimestampListWriter::prepareRecord(String listName, JsonObject document, DBRecordLine* record) {
  record->timestamp = 0;
  if (!dbUtils->getTimestamp(document[__QUARKDB_TS_KEY__], &record->timestamp)) {
    Serial.println("ERROR:Timestamp list needs a valid \"" __QUARKDB_TS_KEY__ "\" (epoch ms integer) at root ->" + listName);
    return false;
  }
  if (!hasFieldsBesidesTimestamp(document)) {
    Serial.println("ERROR:Timestamp list needs at least one field besides \"" __QUARKDB_TS_KEY__ "\" ->" + listName);
    return false;
  }
  dbUtils->serializeTimestampRecord(document, record->timestamp, record->json);
  return true;
}

// Stable insertion sort by "_ts" (the batches are small); of records
// sharing a "_ts" the last one given wins
void DBTimestampListWriter::sortAndDeduplicate(DBRecordLine* records, int* count) {
  for (int i = 1; i < *count; i++) {
    DBRecordLine moving = records[i];
    int j = i;
    while (j > 0 && records[j - 1].timestamp > moving.timestamp) {
      records[j] = records[j - 1];
      j--;
    }
    records[j] = moving;
  }
  int unique = 0;
  for (int i = 0; i < *count; i++) {
    if (unique > 0 && records[unique - 1].timestamp == records[i].timestamp) {
      records[unique - 1] = records[i];
    } else {
      records[unique++] = records[i];
    }
  }
  *count = unique;
}

int DBTimestampListWriter::addRecords(String listName, DBRecordLine* records, int count) {
  return addRecords(listName, records, count, NULL);
}

int DBTimestampListWriter::addRecords(String listName, DBRecordLine* records, int count, DBWriteListener* listener, int maxRecordSize) {
  if (count <= 0) {
    return 0;
  }
  sortAndDeduplicate(records, &count);
  DBRowIds ids(listener, listName, maxRecordSize);
  if (ids.active()) {
    for (int i = 0; i < count; i++) {
      records[i].json = ids.newRecord(records[i].json);
    }
    ids.commit();
  }
  return mergeRecords(listName, records, count, listener);
}

// State of the list: from the marker when it holds one that still matches
// the list file size, else from a scan of the list file, which also repairs
// the marker. Also tells whether the file ends in a partial line. False
// when the list cannot be read.
bool DBTimestampListWriter::listState(String listName, int* count, long long* lastTimestamp, size_t* fileSize, bool* needsNewline) {
  if (!listFileTail(listName, fileSize, needsNewline)) {
    return false;
  }
  size_t cachedSize = 0;
  if (dbUtils->readTimestampState(listName, count, lastTimestamp, &cachedSize) && cachedSize == *fileSize) {
    return true;
  }
  // A scan, not the cache: DBBaseListReader::countRecords() is the plain walk
  *lastTimestamp = QUARKDB_TS_OPEN_START;
  *count = reader->DBBaseListReader::countRecords(listName, lastTimestamp);
  if (*count < 0) {
    return false;
  }
  dbUtils->writeTimestampState(listName, *count, *lastTimestamp, *fileSize);
  return true;
}

// Brackets the install of a rewritten list so the cached state can never
// understate it: cleared before the swap, written exactly after it. A power
// loss in between leaves it cleared, which means a rescan on the next write.
bool DBTimestampListWriter::commitRewrite(String listName, bool writeOk, bool changed, int newCount, long long newLast) {
  if (writeOk && changed && !dbUtils->clearTimestampState(listName)) {
    SPIFFS.remove(dbUtils->getTempFileName(listName));
    return false;
  }
  if (!DBBaseListWriter::commitRewrite(listName, writeOk, changed, newCount, newLast)) {
    return false;
  }
  if (changed) {
    size_t fileSize = 0;
    bool needsNewline = false;
    if (listFileTail(listName, &fileSize, &needsNewline)) {
      dbUtils->writeTimestampState(listName, newCount, newLast, fileSize);
    }
  }
  return true;
}

// Stores sorted, unique records keeping the file sorted and within
// maxRecords. Records newer than everything stored are appended, using
// only the cached state; otherwise the file is rewritten once, merging the
// records in. A record replacing a stored "_ts" never needs room; new
// records are admitted in "_ts" order while the list has room, the rest
// are discarded. Returns the number of records stored.
int DBTimestampListWriter::mergeRecords(String listName, DBRecordLine* records, int count, DBWriteListener* listener) {
  int existing = 0;
  long long last = QUARKDB_TS_OPEN_START;
  size_t fileSize = 0;
  bool needsNewline = false;
  if (!listState(listName, &existing, &last, &fileSize, &needsNewline)) {
    return 0;
  }
  if (last < records[0].timestamp) {
    // None replaces a stored record, so the first ones that fit are appended
    int allowed = allowedNewRecords(listName, existing, count);
    if (allowed == 0) {
      return 0;
    }
    // The state goes first, with the size the file will have: if the append
    // is cut short the sizes differ and the state is rebuilt
    size_t newSize = appendedSize(fileSize, needsNewline, records, allowed);
    if (!dbUtils->writeTimestampState(listName, existing + allowed, records[allowed - 1].timestamp, newSize)) {
      return 0;
    }
    int written = appendLines(listName, records, allowed, needsNewline);
    if (listener != NULL) {
      for (int i = 0; i < written; i++) {
        listener->onRecordAdded(listName, records[i].json);
      }
    }
    return written;
  }
  File dataFile;
  File tempFile;
  if (!beginRewrite(listName, &dataFile, &tempFile)) {
    return 0;
  }
  bool writeOk = true;
  int next = 0;     // next record of the batch to place
  int stored = 0;   // batch records written
  int skipped = 0;  // batch records that found no room
  int total = existing;
  long long newLast = QUARKDB_TS_OPEN_START;
  std::vector<bool> writtenFlags((size_t)count, false);
  // Writes the next batch record as a new record if the list has room
  auto writeNew = [&]() {
    if (total < maxRecords) {
      writeOk = writeLine(tempFile, records[next].json);
      if (writeOk) {
        writtenFlags[next] = true;
      }
      newLast = records[next].timestamp;
      total++;
      stored++;
    } else {
      skipped++;
    }
    next++;
  };
  String line;
  long long lineTimestamp = 0;
  while (writeOk && reader->nextRecordLine(dataFile, &line, &lineTimestamp, NULL)) {
    while (writeOk && next < count && records[next].timestamp < lineTimestamp) {
      writeNew();
    }
    if (writeOk && next < count && records[next].timestamp == lineTimestamp) {
      // Same "_ts": the new record takes the stored one's place and room
      int idx = next++;
      writeOk = writeLine(tempFile, records[idx].json);
      if (writeOk) {
        writtenFlags[idx] = true;
      }
      stored++;
    } else {
      writeOk = writeOk && writeLine(tempFile, line);
    }
    newLast = lineTimestamp;
  }
  while (writeOk && next < count) {
    writeNew();
  }
  dataFile.close();
  tempFile.close();
  if (skipped > 0) {
    Serial.println("ERROR:List full, max records " + String(maxRecords) + " ->" + listName + ", skipping " + String(skipped));
  }
  if (!commitRewrite(listName, writeOk, stored > 0, total, newLast)) {
    return 0;
  }
  if (stored > 0) {
    for (int i = 0; i < count; i++) {
      Serial.println("writing record " + records[i].json);
      if (listener != NULL && writtenFlags[i]) {
        listener->onRecordAdded(listName, records[i].json);
      }
    }
  }
  return stored;
}

// Update object without "_ts" (or with "_ts" null): every matched record
// keeps its own "_ts" and all its other fields are replaced by the update
// object's. With a valid "_ts": the selector must match exactly one record,
// which becomes the update object stored at that "_ts" (taking the place of
// a record already holding it); several matches are refused (-1) before
// anything is written since they cannot all take the same "_ts". An update
// object with an invalid "_ts", or with nothing but a "_ts", is refused.
int DBTimestampListWriter::updateRecords(String listName, JsonDocument* filterDoc, JsonObject* updateObject, DBRowIds* ids) {
  if ((*updateObject)[__QUARKDB_TS_KEY__].isNull()) {
    if (!hasFieldsBesidesTimestamp(*updateObject)) {
      Serial.println("ERROR:Update needs at least one field besides \"" __QUARKDB_TS_KEY__ "\" ->" + listName);
      return -1;
    }
    return rewriteMatches(listName, filterDoc, updateObject, ids);
  }
  DBRecordLine record;
  if (!prepareRecord(listName, *updateObject, &record)) {
    return -1;
  }
  long rowId = 0;
  int matches = countMatches(listName, filterDoc, &rowId);
  if (matches < 0) {
    return -1;
  }
  if (matches > 1) {
    Serial.println("ERROR:Selector matches " + String(matches) + " records; an update with \"" __QUARKDB_TS_KEY__ "\" must match one ->" + listName);
    return -1;
  }
  if (matches == 1) {
    ids->matched(rowId);
    record.json = ids->replacement(record.json, rowId);
  }
  return moveMatch(listName, filterDoc, record, ids);
}

// In-place update: the stored "_ts" with the update object's other fields
void DBTimestampListWriter::replacementLine(JsonObject* updateObject, long long lineTimestamp, String* line) {
  dbUtils->serializeTimestampRecord(*updateObject, lineTimestamp, *line);
}

// Rewrites the list with the (single) matching record dropped and the
// record written where its "_ts" belongs, replacing a stored record with
// that "_ts". Nothing changes when no record matches.
int DBTimestampListWriter::moveMatch(String listName, JsonDocument* filterDoc, const DBRecordLine& record, DBRowIds* ids) {
  File dataFile;
  File tempFile;
  if (!beginRewrite(listName, &dataFile, &tempFile)) {
    return -1;
  }
  JsonObject filter = filterDoc->as<JsonObject>();
  int matchCount = 0;
  int kept = 0;
  long long lastKept = QUARKDB_TS_OPEN_START;
  bool recordWritten = false;
  bool writeOk = true;
  String line;
  long long lineTimestamp = 0;
  while (writeOk && reader->nextRecordLine(dataFile, &line, &lineTimestamp, NULL)) {
    bool isMatch = reader->matches(filter, line);
    if (!recordWritten && lineTimestamp >= record.timestamp) {
      // The record belongs before this line; a line with the same "_ts" is
      // replaced by it
      writeOk = writeLine(tempFile, record.json);
      recordWritten = true;
      kept++;
      lastKept = record.timestamp;
      if (lineTimestamp == record.timestamp) {
        if (isMatch) {
          matchCount++;
        }
        continue;
      }
    }
    if (isMatch) {
      matchCount++;
      continue;
    }
    writeOk = writeOk && writeLine(tempFile, ids->active() ? ids->untouched(line, DBRowIds::idOf(line)) : line);
    kept++;
    lastKept = lineTimestamp;
  }
  if (writeOk && !recordWritten) {
    writeOk = writeLine(tempFile, record.json);
    kept++;
    lastKept = record.timestamp;
  }
  dataFile.close();
  tempFile.close();
  if (matchCount > 0) {
    Serial.println(" updating object" + String(matchCount));
    ids->commit();
  }
  if (!commitRewrite(listName, writeOk, matchCount > 0, kept, lastKept)) {
    return -1;
  }
  return matchCount;
}
