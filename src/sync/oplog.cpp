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

// Oplog implementation, see oplog.h for the file formats
#include "oplog.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

// Whole file as a String. Stream::readString() is not used because on ESP32
// it waits for the stream timeout at end of file.
static String readWholeFile(File& file) {
  String content;
  content.reserve(file.size());
  while (file.available()) {
    content += (char)file.read();
  }
  return content;
}

DBOplog::DBOplog() {
  dbUtils = new DBUtils();
  maxBytes = __QUARKDB_DEFAULT_MAX_OPLOG_BYTES__;
  reset();
}

DBOplog::~DBOplog() {
  delete dbUtils;
}

void DBOplog::reset() {
  recovered = false;
  for (int i = 0; i < __QUARKDB_MAX_SYNC_LISTS__; i++) {
    lists[i].used = false;
  }
}

void DBOplog::setMaxBytes(size_t maxBytes) {
  this->maxBytes = maxBytes;
}

size_t DBOplog::getMaxBytes() {
  return maxBytes;
}

int DBOplog::size() {
  int n = 0;
  for (int i = 0; i < __QUARKDB_MAX_SYNC_LISTS__; i++) {
    if (lists[i].used) {
      n++;
    }
  }
  return n;
}

// index counts used slots only
SyncListState* DBOplog::at(int index) {
  int n = 0;
  for (int i = 0; i < __QUARKDB_MAX_SYNC_LISTS__; i++) {
    if (lists[i].used && n++ == index) {
      return &lists[i];
    }
  }
  return NULL;
}

SyncListState* DBOplog::find(const String& listName) {
  for (int i = 0; i < __QUARKDB_MAX_SYNC_LISTS__; i++) {
    if (lists[i].used && lists[i].name == listName) {
      return &lists[i];
    }
  }
  return NULL;
}

SyncListState* DBOplog::allocate(const String& listName) {
  for (int i = 0; i < __QUARKDB_MAX_SYNC_LISTS__; i++) {
    if (!lists[i].used) {
      SyncListState* s = &lists[i];
      s->used = true;
      s->name = listName;
      s->inst = "";
      s->history = "";
      s->seq = 0;
      s->restore = QUARK_RESTORE_INHERIT;
      s->lost = false;
      s->cloudOnly = false;
      s->rowIdLimit = 0;
      s->nextRowId = 0;
      s->restoreMaxRowId = 0;
      s->format = QUARKDB_SYNC_FORMAT_JSON;
      s->state = QUARK_SYNC_UNKNOWN;
      s->cloudSeq = -1;
      s->queriedAt = 0;
      s->queryMid = 0;
      s->queryFirstMid = 0;
      s->queryRetries = 0;
      s->queryFailed = false;
      s->restoreMid = 0;
      forgetSent(s);
      s->lastRequestAt = 0;
      s->restoreStartedAt = 0;
      s->restoreBytes = 0;
      s->restoreCrc = 0;
      s->restoreCount = 0;
      s->restoreChunk = 0;
      s->restoreInst = "";
      s->restoreSeq = 0;
      s->restoreFromSeq = -1;
      s->restoreAuto = false;
      s->autoRestoreFailed = false;
      s->restoreFormat = 0;
      s->restoreCached = false;
      s->restoreLastTs = -1;
      return s;
    }
  }
  Serial.println("ERROR: Too many synced lists, max " + String(__QUARKDB_MAX_SYNC_LISTS__));
  return NULL;
}

// Sequence number of the newest oplog entry, -1 if there is none
long DBOplog::lastSeqInLog(const String& listName) {
  long last = -1;
  File file = openLog(listName);
  if (!file) {
    return last;
  }
  while (file.available()) {
    String line = file.readStringUntil('\n');
    long seq = parseSeq(line);
    if (seq > last) {
      last = seq;
    }
  }
  file.close();
  return last;
}

// Reads the metadata file into the state and reconciles the sequence
// counter with the oplog (the oplog is appended first, so it may be ahead
// after a power loss)
bool DBOplog::load(SyncListState* state) {
  String fileName = dbUtils->getSyncMetaFileName(state->name);
  File file = SPIFFS.open(fileName, "r");
  if (!file) {
    return false;
  }
  String content = readWholeFile(file);
  file.close();
  JsonDocument doc;
  if (deserializeJson(doc, content)) {
    Serial.println("ERROR: Invalid sync metadata ->" + fileName);
    return false;
  }
  state->inst = String(doc["inst"] | "");
  state->history = String(doc["hist"] | "");
  state->seq = doc["seq"] | 0L;
  if (state->seq < 0) {
    state->seq = 0;
  }
  state->restore = (int8_t)(doc["restore"] | (int)QUARK_RESTORE_INHERIT);
  if (state->restore > QUARK_RESTORE_ON_MISMATCH) {
    state->restore = QUARK_RESTORE_ON_MISMATCH;  // was QUARK_RESTORE_FORCE in earlier versions
  }
  state->lost = (doc["lost"] | 0) != 0;
  state->rowIdLimit = doc["idx"] | 0L;
  if (state->rowIdLimit < 0) {
    state->rowIdLimit = 0;
  }
  state->nextRowId = state->rowIdLimit;
  rememberFormat(state);
  long last = lastSeqInLog(state->name);
  if (last > state->seq) {
    state->seq = last;
    save(state);
  }
  // A staging file from an interrupted restore is useless without its state
  String restoreFile = dbUtils->getRestoreFileName(state->name);
  if (SPIFFS.exists(restoreFile)) {
    SPIFFS.remove(restoreFile);
  }
  // Local changes whose replay on top of a restore was interrupted
  String replayFile = dbUtils->getReplayFileName(state->name);
  if (SPIFFS.exists(replayFile)) {
    Serial.println("WARN: Sync replay of local changes after a restore was interrupted, discarded ->" + state->name);
    SPIFFS.remove(replayFile);
  }
  return true;
}

// The files of a list tell its storage form. If they disappeared (flash
// formatted while running, file lost) the form they last had is kept, so
// that a restore writes the list back as what it was.
uint8_t DBOplog::rememberFormat(SyncListState* state) {
  if (dbUtils->isTimestampList(state->name)) {
    state->format = QUARKDB_SYNC_FORMAT_TIMESTAMP;
  } else if (SPIFFS.exists(dbUtils->getListFileName(state->name)) || SPIFFS.exists(dbUtils->getNewFileName(state->name))) {
    state->format = dbUtils->isCompactList(state->name) ? QUARKDB_SYNC_FORMAT_COMPACT : QUARKDB_SYNC_FORMAT_JSON;
  }
  return state->format;
}

bool DBOplog::save(SyncListState* state) {
  String json = "{\"inst\":\"" + state->inst + "\",\"seq\":" + String(state->seq) +
                ",\"restore\":" + String((int)state->restore);
  if (state->history.length() > 0) {
    json += ",\"hist\":\"" + state->history + "\"";
  }
  if (state->lost) {
    json += ",\"lost\":1";
  }
  if (state->rowIdLimit > 0) {
    json += ",\"idx\":" + String(state->rowIdLimit);
  }
  json += "}";
  String metaFile = dbUtils->getSyncMetaFileName(state->name);
  String newFile = dbUtils->getNewSyncMetaFileName(state->name);
  File file = SPIFFS.open(newFile, "w");
  bool ok = false;
  if (file) {
    ok = file.print(json) == json.length();
    file.close();
  }
  if (!ok) {
    Serial.println("ERROR: Could not write sync metadata ->" + state->name);
    if (SPIFFS.exists(newFile)) {
      SPIFFS.remove(newFile);
    }
    return false;
  }
  // From here on the new file counts, see recoverMeta()
  return (!SPIFFS.exists(metaFile) || SPIFFS.remove(metaFile)) && SPIFFS.rename(newFile, metaFile);
}

SyncListState* DBOplog::get(const String& listName) {
  SyncListState* s = find(listName);
  if (s != NULL) {
    return s;
  }
  if (!recovered) {
    recoverMeta();
  }
  if (!SPIFFS.exists(dbUtils->getSyncMetaFileName(listName))) {
    return NULL;
  }
  s = allocate(listName);
  if (s == NULL) {
    return NULL;
  }
  if (!load(s)) {
    s->used = false;
    return NULL;
  }
  return s;
}

bool DBOplog::isEnabled(const String& listName) {
  SyncListState* s = get(listName);
  return s != NULL && s->inst.length() > 0;
}

static void resetQueryState(SyncListState* s) {
  s->queriedAt = 0;
  s->queryMid = 0;
  s->queryFirstMid = 0;
  s->queryRetries = 0;
  s->queryFailed = false;
}

bool DBOplog::enable(const String& listName, QuarkRestoreMode restore) {
  SyncListState* s = get(listName);
  if (s == NULL) {
    s = allocate(listName);
    if (s == NULL) {
      return false;
    }
  }
  if (s->inst.length() == 0) {
    // New instance: fresh sequence numbers. A tombstone keeps its history
    // so the cloud copy of a deleted instance is never restored.
    s->inst = dbUtils->generateInstanceId();
    s->seq = 0;
    s->lost = false;
    s->state = QUARK_SYNC_UNKNOWN;
    s->cloudSeq = -1;
    s->restoreFromSeq = -1;
    resetQueryState(s);
    forgetSent(s);
    clearLog(listName);
  }
  s->cloudOnly = false;  // the sketch made a list of its own meanwhile
  s->restore = (int8_t)restore;
  rememberFormat(s);
  if (!save(s)) {
    s->used = false;
    return false;
  }
  String offFile = dbUtils->getSyncOffFileName(listName);
  if (SPIFFS.exists(offFile)) {
    SPIFFS.remove(offFile);
  }
  return true;
}

bool DBOplog::markOff(const String& listName) {
  File file = SPIFFS.open(dbUtils->getSyncOffFileName(listName), "w");
  if (!file) {
    Serial.println("ERROR: Could not write sync off marker ->" + listName);
    return false;
  }
  bool ok = file.print("1") == 1;
  file.close();
  return ok;
}

bool DBOplog::isOff(const String& listName) {
  return SPIFFS.exists(dbUtils->getSyncOffFileName(listName));
}

SyncListState* DBOplog::addCloudOnly(const String& listName) {
  SyncListState* s = allocate(listName);
  if (s != NULL) {
    s->cloudOnly = true;
  }
  return s;
}

void DBOplog::forgetCloudOnly(SyncListState* s) {
  String restoreFile = dbUtils->getRestoreFileName(s->name);
  if (SPIFFS.exists(restoreFile)) {
    SPIFFS.remove(restoreFile);
  }
  s->used = false;
}

bool DBOplog::disable(const String& listName) {
  SyncListState* s = get(listName);
  if (s == NULL) {
    return false;
  }
  s->used = false;
  String metaFile = dbUtils->getSyncMetaFileName(listName);
  bool ok = SPIFFS.remove(metaFile);
  String logFile = dbUtils->getOplogFileName(listName);
  if (SPIFFS.exists(logFile)) {
    SPIFFS.remove(logFile);
  }
  String restoreFile = dbUtils->getRestoreFileName(listName);
  if (SPIFFS.exists(restoreFile)) {
    SPIFFS.remove(restoreFile);
  }
  String replayFile = dbUtils->getReplayFileName(listName);
  if (SPIFFS.exists(replayFile)) {
    SPIFFS.remove(replayFile);
  }
  return ok;
}

// The list is gone: remember the instance as deliberately deleted so the
// cloud can be told and its copy is never restored, and stop logging
bool DBOplog::markDropped(const String& listName) {
  SyncListState* s = get(listName);
  if (s == NULL || s->inst.length() == 0) {
    return false;
  }
  // Bounded history, oldest dropped first
  int entries = 1;
  for (unsigned int i = 0; i < s->history.length(); i++) {
    if (s->history[i] == ',') {
      entries++;
    }
  }
  if (s->history.length() == 0) {
    entries = 0;
  }
  while (entries >= __QUARKDB_MAX_INSTANCE_HISTORY__) {
    int comma = s->history.indexOf(',');
    s->history = comma < 0 ? String("") : s->history.substring(comma + 1);
    entries--;
  }
  if (s->history.length() > 0) {
    s->history += ",";
  }
  s->history += s->inst;
  s->inst = "";
  s->lost = false;
  s->seq = s->seq + 1;
  s->state = QUARK_SYNC_UNKNOWN;
  s->cloudSeq = -1;
  s->restoreFromSeq = -1;
  resetQueryState(s);
  forgetSent(s);
  clearLog(listName);
  return save(s);
}

// The list file was created again although an instance is live: it was
// lost (corruption, manual removal) rather than deleted through the API
bool DBOplog::markLost(const String& listName) {
  SyncListState* s = get(listName);
  if (s == NULL || s->inst.length() == 0) {
    return false;
  }
  s->lost = true;
  rememberFormat(s);  // may have been created again in another form
  s->state = QUARK_SYNC_UNKNOWN;
  s->cloudSeq = -1;
  resetQueryState(s);
  return save(s);
}

bool DBOplog::inHistory(const SyncListState* s, const String& inst) {
  if (inst.length() == 0 || s->history.length() == 0) {
    return false;
  }
  int from = 0;
  while (from <= (int)s->history.length()) {
    int comma = s->history.indexOf(',', from);
    String entry = comma < 0 ? s->history.substring(from) : s->history.substring(from, comma);
    if (entry == inst) {
      return true;
    }
    if (comma < 0) {
      break;
    }
    from = comma + 1;
  }
  return false;
}

void DBOplog::rememberSent(SyncListState* s, unsigned long mid, long seq) {
  s->ackMid[s->ackPos] = mid;
  s->ackSeq[s->ackPos] = seq;
  s->ackPos = (uint8_t)((s->ackPos + 1) % __QUARKDB_SYNC_ACK_WINDOW__);
}

long DBOplog::seqOfSent(const SyncListState* s, unsigned long mid) {
  if (mid == 0) {
    return -1;
  }
  for (int i = 0; i < __QUARKDB_SYNC_ACK_WINDOW__; i++) {
    if (s->ackMid[i] == mid) {
      return s->ackSeq[i];
    }
  }
  return -1;
}

void DBOplog::forgetSent(SyncListState* s) {
  for (int i = 0; i < __QUARKDB_SYNC_ACK_WINDOW__; i++) {
    s->ackMid[i] = 0;
    s->ackSeq[i] = -1;
  }
  s->ackPos = 0;
}

bool DBOplog::clearHistory(SyncListState* s) {
  if (s->history.length() == 0 && !s->lost) {
    return true;
  }
  s->history = "";
  s->lost = false;
  return save(s);
}

bool DBOplog::clearLog(const String& listName) {
  String logFile = dbUtils->getOplogFileName(listName);
  if (SPIFFS.exists(logFile)) {
    return SPIFFS.remove(logFile);
  }
  return true;
}

File DBOplog::openLog(const String& listName) {
  return SPIFFS.open(dbUtils->getOplogFileName(listName), "r");
}

// Entries always start with {"seq":N
long DBOplog::parseSeq(const String& line) {
  const char* prefix = "{\"seq\":";
  if (!line.startsWith(prefix)) {
    return -1;
  }
  const char* digits = line.c_str() + strlen(prefix);
  char* end = NULL;
  long seq = strtol(digits, &end, 10);
  if (end == digits || seq < 0) {
    return -1;
  }
  return seq;
}

int DBOplog::countAfter(const String& listName, long fromSeq) {
  int n = 0;
  File file = openLog(listName);
  if (!file) {
    return 0;
  }
  while (file.available()) {
    if (parseSeq(file.readStringUntil('\n')) > fromSeq) {
      n++;
    }
  }
  file.close();
  return n;
}

// Keeps only the newest whole lines that fit in keepBytes. The oplog is at
// most maxBytes so it is rewritten through memory.
bool DBOplog::rollover(const String& listName, size_t keepBytes) {
  String logFile = dbUtils->getOplogFileName(listName);
  File file = SPIFFS.open(logFile, "r");
  if (!file) {
    return false;
  }
  String all = readWholeFile(file);
  file.close();
  unsigned int cut = 0;
  if (all.length() > keepBytes) {
    cut = all.length() - keepBytes;
  }
  // Move to the start of the next line so no partial entry is kept
  if (cut > 0) {
    int newline = all.indexOf('\n', cut - 1);
    cut = newline < 0 ? all.length() : (unsigned int)newline + 1;
  }
  String kept = all.substring(cut);
  file = SPIFFS.open(logFile, "w");
  if (!file) {
    return false;
  }
  bool ok = file.print(kept) == kept.length();
  file.close();
  return ok;
}

long DBOplog::append(const String& listName, const char* op, const String* rowIds, const String* docJson, int count,
                     const String* selectorJson) {
  SyncListState* s = get(listName);
  if (s == NULL || s->inst.length() == 0) {
    return -1;
  }
  long seq = s->seq + 1;
  String line = "{\"seq\":" + String(seq) + ",\"op\":\"" + op + "\"";
  if (rowIds != NULL && rowIds->length() > 0) {
    line += ",\"sel\":" + *rowIds;
  }
  if (docJson != NULL) {
    line += ",\"doc\":" + *docJson;
  }
  if (count >= 0) {
    line += ",\"n\":" + String(count);
  }
  if (selectorJson != NULL) {
    line += ",\"q\":" + *selectorJson;  // last, see messageOf()
  }
  line += "}";
  size_t lineBytes = line.length() + 2;
  bool stored = false;
  if (lineBytes > maxBytes) {
    // Cannot be logged; the sequence gap makes the next sync send a snapshot
    Serial.println("WARN: Oplog entry larger than max oplog bytes, skipped ->" + listName);
  } else {
    String logFile = dbUtils->getOplogFileName(listName);
    size_t current = 0;
    File file = SPIFFS.open(logFile, "r");
    if (file) {
      current = file.size();
      file.close();
    }
    if (current + lineBytes > maxBytes && !rollover(listName, maxBytes - lineBytes)) {
      Serial.println("ERROR: Oplog rollover failed ->" + listName);
    }
    file = SPIFFS.open(logFile, "a");
    if (!file) {
      Serial.println("ERROR: Could not open oplog ->" + listName);
    } else {
      stored = file.println(line) == lineBytes;
      file.close();
    }
  }
  s->seq = seq;
  // The oplog line carries the number; the metadata is refreshed now and
  // then, and always when there is no line to recover the number from
  if (!stored || seq % __QUARKDB_SYNC_META_SAVE_EVERY__ == 0) {
    save(s);
  }
  return seq;
}

// "q" is written last, so everything from its key on is cut off. The key is
// looked for at the root of the entry only: documents may hold a "q" too.
bool DBOplog::messageOf(const String& line, String* message) {
  JsonDocument entry;
  if (deserializeJson(entry, line)) {
    return false;  // torn line (power loss mid-append)
  }
  String op = entry["op"] | "";
  if ((op == "update" || op == "delete") && entry["sel"][__QUARKDB_ROW_ID_KEY__].isNull()) {
    return false;
  }
  *message = line;
  if (entry["q"].isNull()) {
    return true;
  }
  int depth = 0;
  bool text = false;
  for (unsigned int i = 0; i < line.length(); i++) {
    char c = line[i];
    if (text) {
      if (c == '\\') {
        i++;
      } else if (c == '"') {
        text = false;
      }
    } else if (c == '"') {
      if (depth == 1 && line.startsWith("\"q\":", i) && line[i - 1] == ',') {
        *message = line.substring(0, i - 1) + "}";
        return true;
      }
      text = true;
    } else if (c == '{' || c == '[') {
      depth++;
    } else if (c == '}' || c == ']') {
      depth--;
    }
  }
  return false;
}

// The limit is on flash before an id below it is stored in a record
void DBOplog::useRowIds(SyncListState* s, int count) {
  s->nextRowId += count;
  if (s->nextRowId > s->rowIdLimit) {
    s->rowIdLimit = s->nextRowId + __QUARKDB_SYNC_ROW_ID_STEP__;
    save(s);
  }
}

// The caller saves the metadata
void DBOplog::raiseRowIds(SyncListState* s, long highest) {
  if (highest >= s->nextRowId) {
    s->nextRowId = highest + 1;
    if (s->nextRowId > s->rowIdLimit) {
      s->rowIdLimit = s->nextRowId;
    }
  }
}

// Names of the lists that have a file with this suffix
void DBOplog::listFiles(const String& suffix, std::vector<String>* listNames) {
  String prefix = "/__quarkdb__/";
  #if defined (ESP8266)
    Dir dir = SPIFFS.openDir("/");
    while (dir.next()) {
      String path = dir.fileName();
      if (path.startsWith(prefix) && path.endsWith(suffix)) {
        listNames->push_back(path.substring(prefix.length(), path.length() - suffix.length()));
      }
    }
  #elif defined(ESP32)
    File root = SPIFFS.open("/");
    if (root && root.isDirectory()) {
      File file = root.openNextFile();
      while (file) {
        String path = String(file.path());
        file.close();
        if (path.startsWith(prefix) && path.endsWith(suffix)) {
          listNames->push_back(path.substring(prefix.length(), path.length() - suffix.length()));
        }
        file = root.openNextFile();
      }
      root.close();
    }
  #endif
}

// Finishes metadata writes a power loss interrupted. The old file is only
// removed once the new one is complete, so a readable new one is the one to
// keep; a torn one is dropped and the old metadata still stands.
void DBOplog::recoverMeta() {
  recovered = true;
  std::vector<String> names;
  listFiles(".syn", &names);
  for (size_t i = 0; i < names.size(); i++) {
    String newFile = dbUtils->getNewSyncMetaFileName(names[i]);
    String metaFile = dbUtils->getSyncMetaFileName(names[i]);
    JsonDocument doc;
    File file = SPIFFS.open(newFile, "r");
    if (!file) {
      continue;
    }
    String content = readWholeFile(file);
    file.close();
    if (deserializeJson(doc, content)) {
      SPIFFS.remove(newFile);
      continue;
    }
    if (!SPIFFS.exists(metaFile) || SPIFFS.remove(metaFile)) {
      SPIFFS.rename(newFile, metaFile);
    }
  }
}

// Every "<list>.sync" file on flash becomes a cached state
int DBOplog::loadAll() {
  if (!recovered) {
    recoverMeta();
  }
  std::vector<String> names;
  listFiles(".sync", &names);
  for (size_t i = 0; i < names.size(); i++) {
    get(names[i]);
  }
  return size();
}
