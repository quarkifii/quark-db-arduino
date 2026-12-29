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

// Cloud backup protocol implementation, see sync_manager.h for the messages
#include "sync_manager.h"
#include "../reader/list_reader.h"
#include "../writer/list_writer.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif

// Escapes a string for use inside a JSON string literal
static String jsonEscape(const String& in) {
  String out;
  for (unsigned int i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\r') {
      out += "\\r";
    } else if (c == '\t') {
      out += "\\t";
    } else if ((unsigned char)c < 0x20) {
      // other control characters are dropped
    } else {
      out += c;
    }
  }
  return out;
}

static void readStorageStats(size_t& usedSpiffs, size_t& availableSpiffs, size_t& totalSpiffs, uint32_t& freeHeap) {
  usedSpiffs = 0;
  availableSpiffs = 0;
  totalSpiffs = 0;
  freeHeap = ESP.getFreeHeap();
  #if defined(ESP8266)
    FSInfo fsInfo;
    if (SPIFFS.info(fsInfo)) {
      totalSpiffs = fsInfo.totalBytes;
      usedSpiffs = fsInfo.usedBytes;
      availableSpiffs = totalSpiffs >= usedSpiffs ? totalSpiffs - usedSpiffs : 0;
    }
  #elif defined(ESP32)
    totalSpiffs = SPIFFS.totalBytes();
    usedSpiffs = SPIFFS.usedBytes();
    availableSpiffs = totalSpiffs >= usedSpiffs ? totalSpiffs - usedSpiffs : 0;
  #endif
}

// State of the "queryLists" question
#define QUARKDB_LISTS_NEEDED 0   // not asked since boot, or to be asked again
#define QUARKDB_LISTS_WAITING 1
#define QUARKDB_LISTS_KNOWN 2

// Marks a list as needing a fresh query on the next retry window.
static void markQueryNeeded(SyncListState* s) {
  s->state = QUARK_SYNC_UNKNOWN;
  s->queryMid = 0;
  s->queryFirstMid = 0;
  s->queryFailed = true;
  s->queriedAt = millis();
}

DBSyncManager::DBSyncManager() {
  oplog = NULL;
  readProcessor = NULL;
  cacheManager = NULL;
  writeProcessor = NULL;
  dbUtils = new DBUtils();
  transport = NULL;
  enabled = false;
  nextMid = 0;
  listsState = QUARKDB_LISTS_NEEDED;
  listsMid = 0;
  listsAskedAt = 0;
  listsChunk = 0;
  listsRetries = 0;
  hasConnected = false;
  reportDeferred = false;
  pendingConfigReport = false;
  maxRecords = __QUARKDB_MAX_RECORDS__;
  maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  maxListCount = __QUARKDB_MAX_LIST_COUNT__;
  maxCachedList = __QUARKDB_MAX_CACHED_LISTS__;
  maxCacheRecordsSize = __QUARKDB_MAX_CACHE_RECORDS_SIZE__;
  lastReportAt = millis();
}

// Message ids start at a random value so answers to messages of an earlier
// boot can never match, and never hand out 0 (reserved for "none")
unsigned long DBSyncManager::newMid() {
  if (nextMid == 0) {
    nextMid = dbUtils->randomValue();
  }
  nextMid++;
  if (nextMid == 0) {
    nextMid = 1;
  }
  return nextMid;
}

DBSyncManager::~DBSyncManager() {
  delete dbUtils;
}

void DBSyncManager::init(DBOplog* oplog, DBReadProcessor* readProcessor, DBCacheManager* cacheManager,
                         DBWriteProcessor* writeProcessor) {
  this->oplog = oplog;
  this->readProcessor = readProcessor;
  this->cacheManager = cacheManager;
  this->writeProcessor = writeProcessor;
  this->listsState = QUARKDB_LISTS_NEEDED;
  this->hasConnected = false;
  this->reportDeferred = false;
  this->pendingConfigReport = false;
  this->maxCachedList = cacheManager != NULL ? cacheManager->getMaxCachedLists() : __QUARKDB_MAX_CACHED_LISTS__;
  this->maxCacheRecordsSize = cacheManager != NULL ? cacheManager->getMaxCacheRecordsSize() : __QUARKDB_MAX_CACHE_RECORDS_SIZE__;
  this->lastReportAt = millis();
  cloudTask.init(this, readProcessor, writeProcessor);
}

static bool syncConfigFieldsDiffer(const QuarkSyncConfig& a, const QuarkSyncConfig& b) {
  return a.maxOplogBytes != b.maxOplogBytes ||
         a.maxPayloadBytes != b.maxPayloadBytes ||
         a.restoreOnMismatch != b.restoreOnMismatch ||
         a.queryTimeoutMs != b.queryTimeoutMs ||
         a.maxInboundBytes != b.maxInboundBytes ||
         a.maxRestoreBytes != b.maxRestoreBytes ||
         a.restoreTimeoutMs != b.restoreTimeoutMs ||
         a.minCloudRequestIntervalMs != b.minCloudRequestIntervalMs ||
         a.taskChunkBytes != b.taskChunkBytes;
}

void DBSyncManager::markConnected() {
  if (transportConnected()) {
    hasConnected = true;
  }
}

void DBSyncManager::notifyConfigChanged() {
  markConnected();
  if (!hasConnected) {
    return;  // setup phase before first connection: keep 30s initial delay
  }
  if (transportConnected() && config.publishTopic.length() > 0 && !reportHeld()) {
    if (!sendStatusReport()) {
      pendingConfigReport = true;
    }
    return;
  }
  pendingConfigReport = true;
}

void DBSyncManager::setCoreConfig(int maxRecords, int maxRecordSize, int maxListCount) {
  bool changed = this->maxRecords != maxRecords || this->maxRecordSize != maxRecordSize || this->maxListCount != maxListCount;
  this->maxRecords = maxRecords;
  this->maxRecordSize = maxRecordSize;
  this->maxListCount = maxListCount;
  if (changed) {
    notifyConfigChanged();
  }
}

void DBSyncManager::setCacheConfig(int maxCachedList, int maxCacheRecordsSize) {
  bool changed = this->maxCachedList != maxCachedList || this->maxCacheRecordsSize != maxCacheRecordsSize;
  this->maxCachedList = maxCachedList;
  this->maxCacheRecordsSize = maxCacheRecordsSize;
  if (changed) {
    notifyConfigChanged();
  }
}

bool DBSyncManager::enableSync(QuarkTransport* transport, const QuarkSyncConfig& config) {
  if (transport == NULL) {
    Serial.println("ERROR: Sync transport is NULL");
    return false;
  }
  if (config.publishTopic.length() == 0 || config.subscribeTopic.length() == 0) {
    Serial.println("ERROR: Sync topics must not be empty");
    return false;
  }
  if (config.maxPayloadBytes < 64 || config.maxOplogBytes < 64 || config.maxInboundBytes < 64 || config.taskChunkBytes < 64) {
    Serial.println("ERROR: Sync byte limits too small");
    return false;
  }
  bool changed = !enabled || syncConfigFieldsDiffer(this->config, config);
  if (config.publishTopic != this->config.publishTopic || config.subscribeTopic != this->config.subscribeTopic) {
    listsState = QUARKDB_LISTS_NEEDED;  // another cloud account
  }
  this->transport = transport;
  this->config = config;
  this->enabled = true;
  if (!hasConnected && !transportConnected()) {
    this->lastReportAt = millis();
  }
  if (oplog != NULL) {
    oplog->setMaxBytes(config.maxOplogBytes);
  }
  if (changed) {
    notifyConfigChanged();
  }
  return true;
}

void DBSyncManager::disableSync() {
  // Keep transport and config so status reporting / getReport still work
  bool changed = enabled;
  enabled = false;
  if (changed) {
    notifyConfigChanged();
  }
}

bool DBSyncManager::isSyncEnabled() {
  return enabled;
}

bool DBSyncManager::transportConnected() {
  return transport != NULL && transport->connected();
}

bool DBSyncManager::online() {
  return enabled && transportConnected();
}

// Smaller of the configured payload size and what the transport can carry
size_t DBSyncManager::payloadLimit() {
  size_t limit = config.maxPayloadBytes;
  if (transport != NULL) {
    size_t transportLimit = transport->maxPayloadSize(config.publishTopic.c_str());
    if (transportLimit > 0 && transportLimit < limit) {
      limit = transportLimit;
    }
  }
  return limit;
}

bool DBSyncManager::publishPayload(const String& payload) {
  if (!transportConnected() || config.publishTopic.length() == 0) {
    return false;
  }
  if (payload.length() > payloadLimit()) {
    Serial.println("ERROR: Sync message larger than max payload bytes (" + String((unsigned long)payload.length()) + ")");
    return false;
  }
  if (!transport->publish(config.publishTopic.c_str(), payload.c_str())) {
    Serial.println("ERROR: Sync publish failed");
    return false;
  }
  return true;
}

bool DBSyncManager::publish(const String& payload) {
  if (!enabled) {
    return false;
  }
  return publishPayload(payload);
}

// Start of every message; the caller adds its fields and the closing brace
String DBSyncManager::header(const char* type, const String& listName, const String& inst, unsigned long mid) {
  String head = "{\"__quarkdb__msg__\":true,\"type\":\"" + String(type) + "\",\"list\":\"" + listName + "\"";
  head += ",\"inst\":\"" + inst + "\",\"mid\":" + String(mid);
  // Ops on a timestamp list follow its rules (see "Messages" in API.md):
  // the cloud has to know which list is one
  if (listName.length() > 0 && dbUtils->isTimestampList(listName)) {
    head += ",\"ts\":true";
  }
  return head;
}

uint8_t DBSyncManager::listFormat(const String& listName) {
  if (dbUtils->isTimestampList(listName)) {
    return QUARKDB_SYNC_FORMAT_TIMESTAMP;
  }
  return dbUtils->isCompactList(listName) ? QUARKDB_SYNC_FORMAT_COMPACT : QUARKDB_SYNC_FORMAT_JSON;
}

// Whether the cloud copy replaces the local list on a mismatch
bool DBSyncManager::restoreAllowed(SyncListState* s) {
  return s->restore == QUARK_RESTORE_INHERIT ? config.restoreOnMismatch : s->restore != QUARK_RESTORE_NEVER;
}

// The list has no file on flash (it was not deleted through the API if its
// metadata still has an instance)
bool DBSyncManager::listMissing(const String& listName) {
  dbUtils->recoverList(listName);
  return !SPIFFS.exists(dbUtils->getListFileName(listName));
}

// Status driven restore. One that failed (timed out, refused snapshot) is
// not tried again by every following status, which would loop without
// end against a cloud that cannot serve it: the list waits, its local
// changes kept in the oplog, until the next syncCloud() or restoreFromCloud().
// cloudSeq >= 0: the cloud holds this list's own instance up to cloudSeq,
// so every later local entry is missing from its copy and is replayed.
bool DBSyncManager::autoRestore(SyncListState* s, const char* reason, long cloudSeq) {
  if (s->autoRestoreFailed) {
    Serial.println("Sync: automatic restore failed before, waiting for syncCloud() or restoreFromCloud() ->" + s->name);
    s->state = QUARK_SYNC_UNKNOWN;
    return false;
  }
  Serial.println("Sync: " + String(reason) + ", restoring ->" + s->name);
  if (!sendRestore(s)) {
    return false;
  }
  s->restoreAuto = true;
  if (cloudSeq >= 0 && cloudSeq < s->restoreFromSeq) {
    s->restoreFromSeq = cloudSeq;
  }
  return true;
}

// ------------------------------------------------------------ list API ----

bool DBSyncManager::enableListSync(String listName, QuarkListSyncOptions options) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    Serial.println("ERROR:List Name Invalid ->" + listName);
    return false;
  }
  dbUtils->recoverList(listName);
  if (!SPIFFS.exists(dbUtils->getListFileName(listName))) {
    Serial.println("ERROR:List does not exist ->" + listName);
    return false;
  }
  bool wasEnabled = oplog->isEnabled(listName);
  if (!oplog->enable(listName, options.restore)) {
    return false;
  }
  if (!wasEnabled) {
    notifyConfigChanged();
  }
  return true;
}

// Highest "_idx" stored in a list, 0 if its records are not numbered
long DBSyncManager::highestRowId(const String& listName) {
  long highest = 0;
  DBListReader reader;
  if (!reader.open(dbUtils->getListFileName(listName), maxRecordSize)) {
    return 0;
  }
  JsonDocument record;
  int status;
  while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
    long id = status == QUARKDB_RECORD_OK ? DBRowIds::idOf(record.as<JsonVariantConst>()) : 0;
    if (id > highest) {
      highest = id;
    }
  }
  reader.close();
  return highest;
}

long DBSyncManager::nextRowId(const String& listName) {
  if (!oplog->isEnabled(listName)) {
    return 0;
  }
  SyncListState* s = oplog->get(listName);
  if (s->nextRowId == 0) {
    // Never numbered under this metadata: the records may still have ids
    // from an earlier backup
    oplog->raiseRowIds(s, highestRowId(listName));
  }
  return s->nextRowId;
}

void DBSyncManager::useRowIds(const String& listName, int count) {
  if (oplog->isEnabled(listName)) {
    oplog->useRowIds(oplog->get(listName), count);
  }
}

bool DBSyncManager::disableListSync(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return false;
  }
  if (oplog->get(listName) == NULL) {
    return false;
  }
  // Written first: a reset in between must not make the cloud copy look like
  // one this device lost
  bool wasEnabled = oplog->isEnabled(listName);
  if (!(oplog->markOff(listName) && (oplog->disable(listName) || oplog->get(listName) == NULL))) {
    return false;
  }
  if (wasEnabled) {
    notifyConfigChanged();
  }
  return true;
}

bool DBSyncManager::isListSyncEnabled(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return false;
  }
  return oplog->isEnabled(listName);
}

bool DBSyncManager::getSyncInfo(String listName, JsonDocument* info) {
  listName.trim();
  if (info == NULL || !dbUtils->validateListName(listName.c_str())) {
    return false;
  }
  SyncListState* s = oplog->get(listName);
  if (s == NULL) {
    return false;
  }
  static const char* stateNames[] = {"unknown", "queried", "insync", "restoring"};
  (*info)["list"] = s->name;
  (*info)["inst"] = s->inst;
  (*info)["seq"] = s->seq;
  (*info)["cloudSeq"] = s->cloudSeq;
  (*info)["state"] = stateNames[s->state < 4 ? s->state : 0];
  (*info)["pending"] = oplog->countAfter(s->name, s->cloudSeq < 0 ? 0 : s->cloudSeq);
  (*info)["restore"] = (int)s->restore;
  (*info)["history"] = s->history;
  (*info)["lost"] = s->lost;
  (*info)["queryMid"] = s->queryMid;
  (*info)["queryRetries"] = s->queryRetries;
  (*info)["restoreMid"] = s->restoreMid;
  (*info)["syncEnabled"] = enabled;
  return true;
}

// ------------------------------------------------------ local changes ----

void DBSyncManager::onRecordAdded(const String& listName, const String& docJson) {
  if (!oplog->isEnabled(listName)) {
    return;
  }
  afterLocalChange(listName, oplog->append(listName, "add", NULL, &docJson, -1));
}

void DBSyncManager::onRecordsUpdated(const String& listName, const String& rowIds, const String& selectorJson, const String& docJson, int count) {
  if (!oplog->isEnabled(listName)) {
    return;
  }
  afterLocalChange(listName, oplog->append(listName, "update", &rowIds, &docJson, count, &selectorJson));
}

void DBSyncManager::onRecordsDeleted(const String& listName, const String& rowIds, const String& selectorJson, int count) {
  if (!oplog->isEnabled(listName)) {
    return;
  }
  afterLocalChange(listName, oplog->append(listName, "delete", &rowIds, NULL, count, &selectorJson));
}

// The list file is gone. The metadata becomes a tombstone and the instance
// joins the history, so the cloud copy can never be restored by mistake.
// Online, the cloud is told right away; offline, the next syncCloud() asks
// the cloud what it holds and drops it then.
void DBSyncManager::onListDeleted(const String& listName) {
  if (!oplog->isEnabled(listName)) {
    return;
  }
  SyncListState* s = oplog->get(listName);
  String inst = s->inst;
  if (!oplog->markDropped(listName)) {
    return;
  }
  if (online() && !sendDrop(s, inst)) {
    markQueryNeeded(s);
  }
}

// The list was replaced as a whole (import): the oplog cannot describe that,
// so it is cleared and the sequence moves on. The next push then finds the
// gap and sends a snapshot of the new content.
void DBSyncManager::onListReplaced(const String& listName) {
  if (!oplog->isEnabled(listName)) {
    return;
  }
  SyncListState* s = oplog->get(listName);
  if (s->state == QUARK_SYNC_RESTORING) {
    // The local list was replaced as a whole: the cloud copy must not overwrite it
    Serial.println("Sync: list replaced locally, pending restore cancelled ->" + listName);
    s->restoreAuto = false;  // cancelled, not failed
    abortRestore(s);
    s->restoreFromSeq = -1;  // the replaced list supersedes the changes before it
  }
  oplog->rememberFormat(s);  // an import may change it
  oplog->clearLog(listName);
  s->seq = s->seq + 1;
  oplog->save(s);
  afterLocalChange(listName, s->seq);
}

// A list created while its metadata still holds a live instance was lost
// (not deleted through the API): the cloud copy may be the better one
void DBSyncManager::onListCreated(const String& listName) {
  SyncListState* s = oplog->get(listName);
  if (s != NULL && s->cloudOnly) {
    // Now there is a local list of that name: its own sync setting decides
    Serial.println("Sync: list created locally, pending restore cancelled ->" + listName);
    oplog->forgetCloudOnly(s);
    return;
  }
  if (s == NULL || s->inst.length() == 0) {
    return;
  }
  Serial.println("Sync: list was lost and created again ->" + listName);
  oplog->markLost(listName);
}

// Push the new entry right away when the cloud state is known, otherwise
// find out what the cloud has first. Offline changes just accumulate.
void DBSyncManager::afterLocalChange(const String& listName, long seq) {
  if (seq < 0 || !online()) {
    return;
  }
  SyncListState* s = oplog->get(listName);
  if (s == NULL) {
    return;
  }
  checkRestoreTimeout(s);
  if (s->state == QUARK_SYNC_IN_SYNC && s->cloudSeq < 0) {
    s->state = QUARK_SYNC_UNKNOWN;
  }
  if (s->state == QUARK_SYNC_IN_SYNC) {
    pushPending(s);
  } else if (s->state == QUARK_SYNC_UNKNOWN) {
    if (!s->autoRestoreFailed) {
      sendQuery(s);
    }
  } else if (s->state == QUARK_SYNC_QUERIED && config.queryTimeoutMs > 0 &&
             millis() - s->queriedAt >= queryRetryWait(s)) {
    // The answer to the last query never came: ask once more (one message
    // per timeout period, only when there is something new to sync)
    Serial.println("Sync: no answer from cloud, querying again ->" + listName);
    sendQuery(s);
  }
  // QUERIED within the timeout or RESTORING: the entry waits in the oplog
}

// A restore whose chunks stopped coming is abandoned; nothing is retried
void DBSyncManager::checkRestoreTimeout(SyncListState* s) {
  if (s->state == QUARK_SYNC_RESTORING && config.restoreTimeoutMs > 0 &&
      millis() - s->restoreStartedAt >= config.restoreTimeoutMs) {
    Serial.println("Sync: restore timed out ->" + s->name);
    abortRestore(s);
  }
}

// The cloud is known to hold the current instance: the history of deleted
// ones and the lost flag are moot
bool DBSyncManager::settled(SyncListState* s) {
  return oplog->clearHistory(s);
}

// ------------------------------------------------------------ sending ----

// While a list waits for a status, nothing about it is published but
// queries, so the cloud state an answer describes cannot have been changed
// by the device in between: an answer to any query of the current wait is
// as good as the answer to the latest one. A wait starts with the first
// query sent from another state and ends with the answer (or a failure).
bool DBSyncManager::sendQuery(SyncListState* s) {
  unsigned long mid = newMid();
  String msg = header("query", s->name, s->inst, mid) + ",\"seq\":" + String(s->seq) + "}";
  bool waiting = s->state == QUARK_SYNC_QUERIED && s->queryMid != 0;
  s->queriedAt = millis();  // also paces the retry of a failed publish
  if (!publish(msg)) {
    markQueryNeeded(s);
    return false;
  }
  if (waiting) {
    if (s->queryRetries < 255) {
      s->queryRetries++;
    }
  } else {
    s->queryFirstMid = mid;
    s->queryRetries = 0;
  }
  s->queryFailed = false;
  s->state = QUARK_SYNC_QUERIED;
  s->queryMid = mid;
  return true;
}

// mid is one of the queries sent since the list started waiting. Message
// ids only grow (modulo 2^32), so the window is queryFirstMid..queryMid.
bool DBSyncManager::answersOpenQuery(SyncListState* s, unsigned long mid) {
  if (s->state != QUARK_SYNC_QUERIED || s->queryMid == 0 || mid == 0) {
    return false;
  }
  return (unsigned long)(mid - s->queryFirstMid) <= (unsigned long)(s->queryMid - s->queryFirstMid);
}

// queryTimeoutMs, doubled for every retry that got no answer (bounded)
unsigned long DBSyncManager::queryRetryWait(SyncListState* s) {
  unsigned long wait = config.queryTimeoutMs;
  for (uint8_t i = 0; i < s->queryRetries && i < __QUARKDB_SYNC_QUERY_BACKOFF_MAX__; i++) {
    if (wait > 0x7FFFFFFFUL) {
      break;
    }
    wait *= 2;
  }
  return wait;
}

// Called from reportStatus(): a query whose answer was lost (QoS 0, a
// broker or client that dropped it, a cloud that answered late) is sent
// again after queryRetryWait(), and a query that could not be published at
// all after queryTimeoutMs, without waiting for a local change or a
// reconnection. Bounded: at most one query per list per wait.
void DBSyncManager::retryQueries() {
  if (!online() || config.queryTimeoutMs == 0) {
    return;
  }
  unsigned long now = millis();
  if (listsState == QUARKDB_LISTS_WAITING && listsRetries < __QUARKDB_SYNC_QUERY_BACKOFF_MAX__ &&
      (now - listsAskedAt) >> listsRetries >= config.queryTimeoutMs) {
    // Then it waits for the next syncCloud(): this cloud may not know the question
    Serial.println("Sync: cloud did not list its lists, asking again");
    listsRetries++;
    sendQueryLists();
  }
  for (int i = 0; i < oplog->size(); i++) {
    SyncListState* s = oplog->at(i);
    if (s == NULL) {
      continue;
    }
    if (s->state == QUARK_SYNC_IN_SYNC && s->cloudSeq < 0) {
      Serial.println("Sync: cloud seq unknown, querying again ->" + s->name);
      sendQuery(s);
    } else if (s->state == QUARK_SYNC_QUERIED) {
      if (now - s->queriedAt >= queryRetryWait(s)) {
        Serial.println("Sync: no answer from cloud, querying again ->" + s->name +
                       " (retry " + String((unsigned int)s->queryRetries + 1) + ")");
        sendQuery(s);
      }
    } else if (s->state == QUARK_SYNC_UNKNOWN && s->queryFailed && !s->autoRestoreFailed &&
               (s->inst.length() > 0 || s->history.length() > 0) &&
               now - s->queriedAt >= config.queryTimeoutMs) {
      Serial.println("Sync: query was not sent, trying again ->" + s->name);
      sendQuery(s);
    }
  }
}

// Asks which lists the cloud holds, see handleCloudLists()
bool DBSyncManager::sendQueryLists() {
  listsState = QUARKDB_LISTS_WAITING;  // also when not sent: the retry sends it
  listsMid = newMid();
  listsAskedAt = millis();
  listsChunk = 0;
  return publish("{\"__quarkdb__msg__\":true,\"type\":\"queryLists\",\"mid\":" + String(listsMid) + "}");
}

bool DBSyncManager::sendRestore(SyncListState* s, const String& inst, bool timestamp) {
  s->state = QUARK_SYNC_RESTORING;
  s->restoreStartedAt = millis();
  s->restoreBytes = 0;
  s->restoreCrc = 0;
  s->restoreCount = 0;
  s->restoreChunk = 0;
  s->restoreInst = "";
  s->restoreSeq = -1;  // unknown until a chunk carries the cloud's "seq"
  if (s->restoreFromSeq < 0) {
    // Local changes after this are replayed on the restored copy. Kept
    // across a failed attempt, so changes made since the first are not lost
    s->restoreFromSeq = s->seq;
  }
  s->restoreAuto = false;
  unsigned long mid = newMid();
  String msg = header("restore", s->name, inst.length() > 0 ? inst : s->inst, mid);
  if (timestamp) {
    msg += ",\"ts\":true";  // header() only knows it of a local list
  }
  msg += ",\"seq\":" + String(s->seq) + "}";
  if (!publish(msg)) {
    s->state = QUARK_SYNC_UNKNOWN;
    return false;
  }
  s->restoreMid = mid;  // every chunk must carry it
  return true;
}

// Tells the cloud the instance it holds was deleted. The tombstone is
// removed once the message went out.
bool DBSyncManager::sendDrop(SyncListState* s, const String& inst) {
  String msg = header("op", s->name, inst, newMid()) + ",\"seq\":" + String(s->seq) + ",\"op\":\"drop\"}";
  if (!publish(msg)) {
    return false;
  }
  Serial.println("Sync: dropped list reported ->" + s->name);
  // The tombstone and its history of deleted ids stay until a status shows
  // the cloud no longer holds any of them (asked on the next syncCloud()).
  // Forgetting them now would let a list created again under the same name
  // take the deleted copy for one it has no record of.
  s->state = QUARK_SYNC_UNKNOWN;
  return true;
}

// Publishes every oplog entry the cloud does not have yet, in order. A
// missing sequence number (rollover, oversized entry) or an entry that does
// not fit in a message means the log cannot bring the cloud up to date, so
// the current snapshot is sent instead. Returns the number of messages
// published, or -1 if one could not be sent.
int DBSyncManager::pushPending(SyncListState* s) {
  if (s->cloudSeq < 0) {
    markQueryNeeded(s);
    return -1;
  }
  if (s->cloudSeq >= s->seq) {
    return 0;
  }
  long expected = s->cloudSeq + 1;
  int sent = 0;
  bool gap = false;
  size_t limit = payloadLimit();
  File file = oplog->openLog(s->name);
  if (file) {
    while (file.available()) {
      String line = file.readStringUntil('\n');
      line.trim();
      long seq = DBOplog::parseSeq(line);
      if (seq < 0 || seq < expected) {
        continue;
      }
      if (seq > expected) {
        gap = true;
        break;
      }
      // A torn line cannot be replayed, nor a change to records without id
      String entry;
      if (!DBOplog::messageOf(line, &entry)) {
        gap = true;
        break;
      }
      unsigned long mid = newMid();
      String msg = header("op", s->name, s->inst, mid) + "," + entry.substring(1);
      if (msg.length() > limit) {
        gap = true;
        break;
      }
      if (!publish(msg)) {
        file.close();
        return -1;
      }
      DBOplog::rememberSent(s, mid, seq);
      s->cloudSeq = seq;
      expected++;
      sent++;
    }
    file.close();
  }
  if (!gap && expected <= s->seq) {
    gap = true;
  }
  if (gap) {
    Serial.println("Sync: oplog incomplete, sending snapshot ->" + s->name);
    if (pushSnapshot(s) < 0) {
      return -1;
    }
    sent++;
  }
  return sent;
}

// Publishes the whole list as snapshot chunks that fit the payload limit.
// Returns the number of chunks, or -1 if one could not be sent.
int DBSyncManager::pushSnapshot(SyncListState* s) {
  dbUtils->recoverList(s->name);
  String fileName = dbUtils->getListFileName(s->name);
  if (!SPIFFS.exists(fileName)) {
    Serial.println("ERROR: Sync list missing ->" + s->name);
    return -1;
  }
  uint8_t format = listFormat(s->name);
  DBListReader reader;
  if (!reader.open(fileName, maxRecordSize)) {
    Serial.println("ERROR: Sync could not read list ->" + s->name);
    return -1;
  }
  if (s->seq < 0) {
    s->seq = 0;
  }
  size_t limit = payloadLimit();
  // Each chunk gets its own message id; the header size does not depend on it
  String tail = ",\"seq\":" + String(s->seq) + ",\"i\":";
  size_t headLength = header("snapshot", s->name, s->inst, 0).length() + 10 + tail.length();
  // room for the chunk index, ",\"last\":false,\"docs\":[", "]}" and the
  // ",\"crc\":N,\"count\":N" of the last chunk
  size_t overhead = headLength + 10 + 23 + 2 + 32;
  long chunk = 0;
  unsigned long mid = 0;
  unsigned long crc = 0;
  long count = 0;
  String docs;
  bool ok = true;
  JsonDocument record;
  String line;
  int status;
  // Same records as reads see: corrupt, torn or oversized ones are skipped,
  // and so are lines of a timestamp list without a valid "_ts"
  while (ok && (status = reader.next(&record, &line)) != QUARKDB_RECORD_END) {
    if (status != QUARKDB_RECORD_OK || !record.is<JsonObject>()) {
      continue;
    }
    if (format == QUARKDB_SYNC_FORMAT_TIMESTAMP) {
      long long timestamp = 0;
      if (!dbUtils->getTimestamp(record[__QUARKDB_TS_KEY__], &timestamp)) {
        continue;
      }
    }
    if (reader.isCompact()) {
      // Compact lists hold MessagePack: the cloud gets the same JSON a read returns
      line = "";
      serializeJson(record, line);
    }
    if (docs.length() > 0 && overhead + docs.length() + 1 + line.length() > limit) {
      mid = newMid();
      ok = publish(header("snapshot", s->name, s->inst, mid) + tail + String(chunk) + ",\"last\":false,\"docs\":[" + docs + "]}");
      chunk++;
      docs = "";
    }
    if (docs.length() > 0) {
      docs += ",";
    }
    docs += line;
    // Integrity check the cloud verifies: every document plus "\n"
    crc = DBUtils::crc32(crc, line.c_str(), line.length());
    crc = DBUtils::crc32(crc, "\n", 1);
    count++;
  }
  if (reader.outOfMemory()) {
    // The snapshot would be incomplete; the last chunk, which commits it, is not sent
    Serial.println("ERROR: Sync snapshot stopped, not enough free memory ->" + s->name);
    ok = false;
  }
  reader.close();
  if (ok) {
    mid = newMid();
    ok = publish(header("snapshot", s->name, s->inst, mid) + tail + String(chunk) + ",\"last\":true,\"docs\":[" + docs +
                 "],\"crc\":" + String(crc) + ",\"count\":" + String(count) + "}");
  }
  if (!ok) {
    markQueryNeeded(s);
    return -1;
  }
  DBOplog::rememberSent(s, mid, s->seq);  // the last chunk commits the snapshot
  s->cloudSeq = s->seq;
  s->state = QUARK_SYNC_IN_SYNC;
  s->restoreFromSeq = -1;  // the cloud now has the local changes
  settled(s);
  Serial.println("Sync: snapshot sent ->" + s->name + " (" + String(chunk + 1) + " chunks)");
  return (int)chunk + 1;
}

// ---------------------------------------------------------- public API ----

// Subscribes and asks the cloud what it holds for every synced list,
// including tombstones of deleted lists (the answer tells which deleted
// instance to drop). The first call after a boot also asks which lists the
// cloud holds, to restore the ones this device does not have. Returns the
// number of lists queried, -1 if sync is not enabled or the transport is
// offline.
int DBSyncManager::syncCloud() {
  if (!online()) {
    return -1;
  }
  markConnected();
  if (!transport->subscribe(config.subscribeTopic.c_str())) {
    Serial.println("ERROR: Sync subscribe failed ->" + config.subscribeTopic);
    return -1;
  }
  // Restores of cloud only lists the last connection did not finish start over
  for (int i = oplog->size() - 1; i >= 0; i--) {
    SyncListState* s = oplog->at(i);
    if (s != NULL && s->cloudOnly) {
      oplog->forgetCloudOnly(s);
      listsState = QUARKDB_LISTS_NEEDED;
    }
  }
  oplog->loadAll();
  int queried = 0;
  for (int i = 0; i < oplog->size(); i++) {
    SyncListState* s = oplog->at(i);
    if (s == NULL) {
      continue;
    }
    if (s->inst.length() == 0 && s->history.length() == 0) {
      continue;  // nothing to tell or ask
    }
    s->autoRestoreFailed = false;  // a new connection may get further
    if (s->state == QUARK_SYNC_RESTORING) {
      checkRestoreTimeout(s);
      if (s->state == QUARK_SYNC_RESTORING) {
        continue;  // keep waiting for the chunks already requested
      }
    }
    if (sendQuery(s)) {
      queried++;
    }
  }
  // After the queries, so what the cloud lists is newer than their answers
  if (listsState != QUARKDB_LISTS_KNOWN) {
    listsRetries = 0;
    sendQueryLists();
  }
  return queried;
}

String DBSyncManager::statusHeader(long chunk, unsigned long mid) {
  String head = "{\"__quarkdb__msg__\":true,\"type\":\"dbStatus\"";
  head += ",\"mid\":" + String(mid) + ",\"i\":" + String(chunk);
  return head;
}

String DBSyncManager::statusMetaJson() {
  size_t usedSpiffs = 0;
  size_t availableSpiffs = 0;
  size_t totalSpiffs = 0;
  uint32_t freeHeap = 0;
  readStorageStats(usedSpiffs, availableSpiffs, totalSpiffs, freeHeap);

  String out = ",\"storage\":{\"usedSpiffs\":" + String((unsigned long)usedSpiffs) +
               ",\"availableSpiffs\":" + String((unsigned long)availableSpiffs) +
               ",\"totalSpiffs\":" + String((unsigned long)totalSpiffs) +
               ",\"freeHeap\":" + String((unsigned long)freeHeap) + "}";
  out += ",\"syncConfig\":{\"isSyncEnabled\":" + String(enabled ? "true" : "false") +
         ",\"maxOplogBytes\":" + String((unsigned long)config.maxOplogBytes) +
         ",\"maxPayloadBytes\":" + String((unsigned long)config.maxPayloadBytes) +
         ",\"restoreOnMismatch\":" + String(config.restoreOnMismatch ? "true" : "false") +
         ",\"queryTimeoutMs\":" + String(config.queryTimeoutMs) +
         ",\"maxInboundBytes\":" + String((unsigned long)config.maxInboundBytes) +
         ",\"maxRestoreBytes\":" + String((unsigned long)config.maxRestoreBytes) +
         ",\"restoreTimeoutMs\":" + String(config.restoreTimeoutMs) +
         ",\"minCloudRequestIntervalMs\":" + String(config.minCloudRequestIntervalMs) +
         ",\"cloudTasksEnabled\":" + String(cloudTask.isEnabled() ? "true" : "false") +
         ",\"taskChunkBytes\":" + String((unsigned long)config.taskChunkBytes) + "}";
  int maxCachedList = cacheManager != NULL ? cacheManager->getMaxCachedLists() : __QUARKDB_MAX_CACHED_LISTS__;
  int maxCacheRecordsSize = cacheManager != NULL ? cacheManager->getMaxCacheRecordsSize() : __QUARKDB_MAX_CACHE_RECORDS_SIZE__;
  out += ",\"coreConfig\":{\"maxRecord\":" + String(maxRecords) +
         ",\"maxRecordSize\":" + String(maxRecordSize) +
         ",\"maxListCount\":" + String(maxListCount) +
         ",\"maxCachedList\":" + String(maxCachedList) +
         ",\"maxCacheRecordsSize\":" + String(maxCacheRecordsSize) +
         ",\"filterSize\":" + String(__QUARKDB_FILTER_SIZE__) +
         ",\"updateCmdSize\":" + String(__QUARKDB_UPDATE_CMD_SIZE__) + "}";
  return out;
}

String DBSyncManager::listStatusJson(const String& listName) {
  int recordCount = readProcessor != NULL ? readProcessor->getRecordCount(listName) : 0;
  if (recordCount < 0) {
    recordCount = 0;
  }
  const char* listType = "jsonl";
  if (dbUtils->isCompactList(listName)) {
    listType = "compact";
  } else if (dbUtils->isTimestampList(listName)) {
    listType = "timestamp";
  } else if (cacheManager != NULL && cacheManager->isEnabled(listName)) {
    listType = "cached";
  }
  SyncListState* s = oplog != NULL ? oplog->get(listName) : NULL;
  bool listSyncEnabled = (s != NULL && s->inst.length() > 0);
  int syncState = 0;
  long seq = 0;
  long cloudSeq = -1;
  int pending = 0;
  if (listSyncEnabled) {
    syncState = (int)s->state;
    seq = s->seq;
    cloudSeq = s->cloudSeq;
    pending = oplog->countAfter(listName, s->cloudSeq < 0 ? 0 : s->cloudSeq);
  }
  return "{\"listName\":\"" + jsonEscape(listName) +
         "\",\"type\":\"" + String(listType) +
         "\",\"recordCount\":" + String(recordCount) +
         ",\"isListSyncEnabled\":" + String(listSyncEnabled ? "true" : "false") +
         ",\"state\":" + String(syncState) +
         ",\"seq\":" + String(seq) +
         ",\"cloudSeq\":" + String(cloudSeq) +
         ",\"pending\":" + String(pending) + "}";
}

// After a boot this device may lack lists the cloud has (flash wiped): a
// report would describe a state that is about to change. It waits for the
// answer to "queryLists" and the restores that follow from it, but not for
// ever: not for a cloud that does not answer, nor for a restore that stalls.
bool DBSyncManager::reportHeld() {
  if (!enabled || oplog == NULL) {
    return false;
  }
  if (listsState == QUARKDB_LISTS_WAITING) {
    bool willRetry = config.queryTimeoutMs > 0 && listsRetries < __QUARKDB_SYNC_QUERY_BACKOFF_MAX__;
    unsigned long wait = config.queryTimeoutMs > 0 ? config.queryTimeoutMs : __QUARKDB_STATUS_REPORT_INTERVAL_MS__;
    if (willRetry || millis() - listsAskedAt < wait) {
      return true;
    }
  }
  unsigned long limit = config.restoreTimeoutMs > 0 ? config.restoreTimeoutMs : 2 * __QUARKDB_STATUS_REPORT_INTERVAL_MS__;
  for (int i = 0; i < oplog->size(); i++) {
    SyncListState* s = oplog->at(i);
    if (s != NULL && s->cloudOnly && s->state == QUARK_SYNC_RESTORING && millis() - s->restoreStartedAt < limit) {
      return true;
    }
  }
  return false;
}

bool DBSyncManager::sendStatusReport() {
  if (!transportConnected() || config.publishTopic.length() == 0) {
    return false;
  }
  std::vector<String> names;
  if (dbUtils != NULL) {
    dbUtils->listNames(&names);
  }
  size_t limit = payloadLimit();
  long chunk = 0;
  size_t pos = 0;
  while (true) {
    unsigned long mid = newMid();
    String head = statusHeader(chunk, mid);
    String meta = (chunk == 0) ? statusMetaJson() : String("");
    // Conservative wrapper using ",\"last\":false" (13 bytes >= ",\"last\":true" 12 bytes)
    size_t baseLen = head.length() + 13 + meta.length() + 15 + 2;
    if (baseLen > limit) {
      Serial.println("ERROR: Sync message larger than max payload bytes (" + String((unsigned long)baseLen) + ")");
      return false;
    }
    String items;
    while (pos < names.size()) {
      const String& listName = names[pos];
      if (listName.length() == 0) {
        pos++;
        continue;
      }
      String item = listStatusJson(listName);
      size_t comma = items.length() > 0 ? 1 : 0;
      if (baseLen + items.length() + comma + item.length() > limit) {
        if (items.length() == 0 && chunk > 0) {
          Serial.println("ERROR: Sync message larger than max payload bytes");
          return false;
        }
        break;
      }
      if (comma) {
        items += ",";
      }
      items += item;
      pos++;
    }
    bool isLast = (pos >= names.size());
    String payload = head + (isLast ? ",\"last\":true" : ",\"last\":false") + meta + ",\"listConfig\":[" + items + "]}";
    if (!publishPayload(payload)) {
      return false;
    }
    if (isLast) {
      lastReportAt = millis();
      reportDeferred = false;
      pendingConfigReport = false;
      return true;
    }
    chunk++;
  }
}

bool DBSyncManager::reportStatus() {
  retryQueries();
  markConnected();
  if (!transportConnected() || config.publishTopic.length() == 0) {
    return false;
  }
  if (!reportDeferred && !pendingConfigReport && millis() - lastReportAt < __QUARKDB_STATUS_REPORT_INTERVAL_MS__) {
    return false;
  }
  if (reportHeld()) {
    return false;
  }
  return sendStatusReport();
}

// On demand pull. Returns 1 when the request went out, 0 when offline or
// the publish failed, -1 when the list is not synced.
int DBSyncManager::restoreFromCloud(String listName) {
  listName.trim();
  if (!enabled || !dbUtils->validateListName(listName.c_str())) {
    return -1;
  }
  SyncListState* s = oplog->get(listName);
  if (s == NULL || s->inst.length() == 0) {
    return -1;
  }
  if (!online()) {
    return 0;
  }
  s->autoRestoreFailed = false;
  return sendRestore(s) ? 1 : 0;
}

bool DBSyncManager::isQuarkDBMessage(const char* topic, const String& payload) {
  (void)topic;
  if (payload.length() == 0) {
    return false;
  }
  if (config.maxInboundBytes > 0 && payload.length() > config.maxInboundBytes) {
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, payload)) {
    return false;
  }
  JsonObject msg = doc.as<JsonObject>();
  if (msg.isNull()) {
    return false;
  }
  return msg["__quarkdb__msg__"].is<bool>() && msg["__quarkdb__msg__"].as<bool>();
}

bool DBSyncManager::handleMessage(const char* topic, const String& payload) {
  markConnected();
  bool wasHeld = reportHeld();
  bool handled = processMessage(topic, payload);
  if ((reportDeferred || (wasHeld && pendingConfigReport)) && !reportHeld()) {
    sendStatusReport();  // this message completed what the report waited for
  }
  return handled;
}

bool DBSyncManager::processMessage(const char* topic, const String& payload) {
  if (transport == NULL || topic == NULL || config.subscribeTopic.length() == 0 ||
      !topicMatches(config.subscribeTopic.c_str(), topic)) {
    return false;
  }
  if (payload.length() > config.maxInboundBytes) {
    Serial.println("ERROR: Sync message larger than max inbound bytes, dropped");
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, payload)) {
    Serial.println("ERROR: Sync message is not valid JSON");
    return false;
  }
  JsonObject msg = doc.as<JsonObject>();
  if (msg.isNull()) {
    return false;
  }
  String type = msg["type"] | "";
  if (type == "getReport" && reportHeld()) {
    reportDeferred = true;
    return true;
  }
  if (type == "getReport") {
    return sendStatusReport();
  }
  if (type == "pushImport" || type == "pushExport") {
    return cloudTask.start(msg, type == "pushImport");
  }
  if (!enabled) {
    return false;
  }
  if (type == "cloudLists") {
    return handleCloudLists(msg);
  }
  String listName = msg["list"] | "";
  if (listName.length() == 0 || !dbUtils->validateListName(listName.c_str())) {
    return false;
  }
  SyncListState* s = oplog->get(listName);
  if (s == NULL) {
    return false;  // not a synced list
  }
  checkRestoreTimeout(s);
  if (type == "status") {
    // Only the answer to the open query may cause traffic: a status for an
    // earlier query or an unsolicited one is ignored
    if (s->state != QUARK_SYNC_QUERIED) {
      Serial.println("Sync: status ignored, no query open ->" + listName);
      return false;
    }
    if (!msg["mid"].is<unsigned long>() || !answersOpenQuery(s, msg["mid"].as<unsigned long>())) {
      Serial.println("Sync: status ignored, mid " + (msg["mid"].is<unsigned long>() ? String(msg["mid"].as<unsigned long>()) : String("missing or not a number")) +
                     " is not an open query (" + String(s->queryFirstMid) + ".." + String(s->queryMid) + ") ->" + listName);
      return false;
    }
    s->queryMid = 0;  // answered; a duplicate or a later answer of the same wait is ignored
    s->queryFirstMid = 0;
    s->queryRetries = 0;
    return handleStatus(s, msg);
  }
  if (type == "ack") {
    return handleAck(s, msg);
  }
  if (type == "request") {
    return handleRequest(s, msg);
  }
  if (type == "snapshot") {
    return handleSnapshot(s, msg);
  }
  return false;
}

// The lists the cloud holds, answer to "queryLists". A missing chunk leaves
// the question open, so it is asked again
bool DBSyncManager::handleCloudLists(JsonObject msg) {
  if (listsState != QUARKDB_LISTS_WAITING || !msg["mid"].is<unsigned long>() || msg["mid"].as<unsigned long>() != listsMid) {
    Serial.println("Sync: cloud lists ignored, not the answer to the open question");
    return false;
  }
  if ((msg["i"] | 0L) != listsChunk || !msg["lists"].is<JsonArray>()) {
    Serial.println("ERROR: Sync cloud lists chunk missing or invalid");
    return false;
  }
  listsChunk++;
  listsAskedAt = millis();
  for (JsonVariant entry : msg["lists"].as<JsonArray>()) {
    restoreCloudOnly(entry.as<JsonObject>());
  }
  if (msg["last"] | false) {
    listsState = QUARKDB_LISTS_KNOWN;
  }
  return true;
}

// Restores a list of the cloud if this device does not have it
void DBSyncManager::restoreCloudOnly(JsonObject entry) {
  String listName = entry["list"] | "";
  String inst = entry["inst"] | "";
  if (inst.length() == 0 || !dbUtils->validateListName(listName.c_str())) {
    return;
  }
  if (oplog->get(listName) != NULL) {
    return;  // synced or deleted here: the answer to its own query settles it
  }
  if (!listMissing(listName)) {
    return;  // a local list that is not synced
  }
  if (oplog->isOff(listName)) {
    Serial.println("Sync: sync was switched off here, cloud copy left alone ->" + listName);
    return;
  }
  int count = dbUtils->listCount();
  for (int i = 0; i < oplog->size(); i++) {
    if (oplog->at(i)->cloudOnly) {
      count++;
    }
  }
  if (count >= maxListCount) {
    Serial.println("ERROR: List limit of " + String(maxListCount) + " reached, not restored from the cloud ->" + listName);
    return;
  }
  SyncListState* s = oplog->addCloudOnly(listName);
  if (s == NULL) {
    Serial.println("ERROR: List not restored from the cloud ->" + listName);
    return;
  }
  // A snapshot without "listType" is written in this form
  String listType = entry["listType"] | "";
  s->format = listType == "timestamp" ? QUARKDB_SYNC_FORMAT_TIMESTAMP
                                      : (listType == "compact" ? QUARKDB_SYNC_FORMAT_COMPACT : QUARKDB_SYNC_FORMAT_JSON);
  long seq = entry["seq"] | 0L;
  s->seq = seq >= 0 ? seq : 0;
  Serial.println("Sync: list is only in the cloud, restoring ->" + listName);
  sendRestore(s, inst, listType == "timestamp");
}

// Authoritative cloud state, answer to a query (state QUERIED)
bool DBSyncManager::handleStatus(SyncListState* s, JsonObject msg) {
  String cloudInst = msg["inst"] | "";
  long cloudSeq = msg["seq"] | 0L;
  if (s->inst.length() == 0) {
    // Tombstone: drop the deleted instance if the cloud still holds it.
    // Anything else there is not ours to touch; the tombstone is done.
    if (DBOplog::inHistory(s, cloudInst)) {
      return sendDrop(s, cloudInst);
    }
    return oplog->disable(s->name);
  }
  if (cloudInst.length() == 0) {
    // Cloud has no copy: device is master
    return pushSnapshot(s) >= 0;
  }
  if (!DBOplog::inHistory(s, cloudInst) && listMissing(s->name)) {
    return autoRestore(s, "local list is gone", cloudInst == s->inst ? cloudSeq : -1);
  }
  if (cloudInst != s->inst) {
    if (DBOplog::inHistory(s, cloudInst)) {
      // An instance this device deleted on purpose: replace it, never restore it
      Serial.println("Sync: cloud holds a deleted instance, sending snapshot ->" + s->name);
      return pushSnapshot(s) >= 0;
    }
    // Not this list's instance and unknown to this device (flash wiped,
    // another device's copy, or a new list under the same name)
    if (restoreAllowed(s)) {
      return autoRestore(s, "cloud holds another instance", -1);
    }
    Serial.println("Sync: cloud holds another instance (" + cloudInst + "), sending snapshot ->" + s->name);
    return pushSnapshot(s) >= 0;
  }
  if (s->lost) {
    // Same instance, but the local file was lost and created again: the
    // cloud copy is the complete one
    if (restoreAllowed(s)) {
      return autoRestore(s, "local list was lost", cloudSeq);
    }
    return pushSnapshot(s) >= 0;
  }
  if (cloudSeq < 0 || cloudSeq > s->seq) {
    // Cloud has no valid sequence or is ahead of a master that never went back: realign it
    return pushSnapshot(s) >= 0;
  }
  s->cloudSeq = cloudSeq;
  s->state = QUARK_SYNC_IN_SYNC;
  s->restoreFromSeq = -1;  // no restore: the pending ops go out as they are
  settled(s);
  if (cloudSeq == s->seq) {
    return true;
  }
  return pushPending(s) >= 0;
}

// The cloud found a hole and asks for sequence numbers "from".."to". The
// device can only replay what its oplog still holds from "from" onwards,
// so this is the status case "cloud has from - 1": pushPending() replays
// the range (and everything after it) or falls back to a snapshot when
// the oldest entry left is newer than "from". Throttled per list.
bool DBSyncManager::handleRequest(SyncListState* s, JsonObject msg) {
  String cloudInst = msg["inst"] | "";
  if (s->inst.length() == 0 || s->lost || cloudInst != s->inst || !msg["from"].is<long>()) {
    return false;
  }
  if (s->state == QUARK_SYNC_RESTORING) {
    return false;
  }
  if (s->lastRequestAt != 0 && millis() - s->lastRequestAt < config.minCloudRequestIntervalMs) {
    Serial.println("Sync: cloud request throttled ->" + s->name);
    return false;
  }
  s->lastRequestAt = millis();
  long from = msg["from"].as<long>();
  if (from < 1) {
    from = 1;
  }
  if (from > s->seq + 1) {
    // Asked for numbers this instance never handed out: realign the cloud
    return pushSnapshot(s) >= 0;
  }
  s->cloudSeq = from - 1;
  s->state = QUARK_SYNC_IN_SYNC;
  return pushPending(s) >= 0;
}

// Acknowledgement of one published message, identified by its "mid". The
// seq that message carried becomes the known cloud position if it is
// further than what is known; older or repeated acks change nothing, so
// the order in which acks arrive does not matter. Never causes a message.
bool DBSyncManager::handleAck(SyncListState* s, JsonObject msg) {
  if (s->inst.length() == 0 || s->lost || !msg["mid"].is<unsigned long>()) {
    return false;
  }
  if (msg["inst"].is<const char*>() && String(msg["inst"] | "") != s->inst) {
    return false;
  }
  long seq = DBOplog::seqOfSent(s, msg["mid"].as<unsigned long>());
  if (seq < 0) {
    return false;  // not a message of this instance, or too old to matter
  }
  if (seq > s->cloudSeq) {
    s->cloudSeq = seq;
  }
  return true;
}

void DBSyncManager::abortRestore(SyncListState* s) {
  String restoreFile = dbUtils->getRestoreFileName(s->name);
  if (SPIFFS.exists(restoreFile)) {
    SPIFFS.remove(restoreFile);
  }
  s->state = QUARK_SYNC_UNKNOWN;
  s->restoreMid = 0;
  s->restoreChunk = 0;
  s->restoreBytes = 0;
  s->restoreCrc = 0;
  s->restoreCount = 0;
  if (s->restoreAuto) {
    s->autoRestoreFailed = true;
  }
  s->restoreAuto = false;
}

// Snapshot chunks from the cloud, only while a restore was requested.
// Records are staged in "<list>.rst"; the last chunk installs the file
// through the same ".new" swap that update/delete use, then the list
// adopts the cloud instance id and sequence number.
bool DBSyncManager::handleSnapshot(SyncListState* s, JsonObject msg) {
  if (s->state != QUARK_SYNC_RESTORING) {
    return false;
  }
  // Chunks answer one specific restore request
  if (!msg["mid"].is<unsigned long>() || msg["mid"].as<unsigned long>() != s->restoreMid) {
    return false;
  }
  if (s->cloudOnly && !listMissing(s->name)) {
    Serial.println("Sync: list created locally, restore cancelled ->" + s->name);
    oplog->forgetCloudOnly(s);
    return false;
  }
  long index = msg["i"] | 0L;
  bool last = msg["last"] | false;
  if (index != s->restoreChunk) {
    Serial.println("ERROR: Sync snapshot chunk out of order, restore aborted ->" + s->name);
    abortRestore(s);
    return false;
  }
  if (index == 0) {
    // The copy is restored as the list type that was backed up, which the
    // cloud knows from "listConfig" in the dbStatus reports. A cloud
    // that does not tell gets the local list's form, also when the list is
    // gone from flash (formatted while running)
    String listType = msg["listType"] | "";
    s->restoreCached = listType == "cached";
    if (listType == "jsonl" || s->restoreCached) {
      s->restoreFormat = QUARKDB_SYNC_FORMAT_JSON;
    } else if (listType == "compact") {
      s->restoreFormat = QUARKDB_SYNC_FORMAT_COMPACT;
    } else if (listType == "timestamp") {
      s->restoreFormat = QUARKDB_SYNC_FORMAT_TIMESTAMP;
    } else {
      s->restoreFormat = oplog->rememberFormat(s);
    }
    s->restoreLastTs = QUARKDB_TS_OPEN_START;
    s->restoreMaxRowId = 0;
    s->restoreInst = String(msg["inst"] | "");
    if (s->restoreInst.length() == 0) {
      Serial.println("ERROR: Sync snapshot without instance id, restore aborted ->" + s->name);
      abortRestore(s);
      return false;
    }
  }
  if (msg["seq"].is<long>() && msg["seq"].as<long>() >= 0) {
    s->restoreSeq = msg["seq"].as<long>();
  }
  String restoreFile = dbUtils->getRestoreFileName(s->name);
  DBListWriter writer;
  if (!writer.open(restoreFile, s->restoreFormat == QUARKDB_SYNC_FORMAT_COMPACT, index != 0)) {
    writer.close();
    Serial.println("ERROR: Sync could not stage snapshot ->" + s->name);
    abortRestore(s);
    return false;
  }
  bool ok = true;
  const char* refused = NULL;
  JsonArray docs = msg["docs"].as<JsonArray>();
  for (JsonVariant doc : docs) {
    if (!doc.is<JsonObject>()) {
      continue;
    }
    String line;
    serializeJson(doc, line);
    s->restoreBytes += line.length() + 2;
    if (s->restoreBytes > config.maxRestoreBytes) {
      ok = false;
      break;
    }
    if (maxRecords > 0 && s->restoreCount >= maxRecords) {
      refused = "more records than max records";
      break;
    }
    // The records keep their ids; one that is no id is dropped
    long rowId = DBRowIds::idOf(doc.as<JsonVariantConst>());
    if (rowId == 0) {
      doc.remove(__QUARKDB_ROW_ID_KEY__);
    } else if (rowId > s->restoreMaxRowId) {
      s->restoreMaxRowId = rowId;
    }
    if (s->restoreFormat == QUARKDB_SYNC_FORMAT_TIMESTAMP) {
      // Stored sorted and unique by "_ts", with "_ts" first, exactly as the
      // writer keeps a timestamp list; anything else would break range reads
      JsonObject object = doc.as<JsonObject>();
      long long timestamp = 0;
      if (!dbUtils->getTimestamp(object[__QUARKDB_TS_KEY__], &timestamp) ||
          object.size() < (rowId > 0 ? 3U : 2U)) {
        refused = "timestamp record without a valid \"" __QUARKDB_TS_KEY__ "\"";
        break;
      }
      if (timestamp <= s->restoreLastTs) {
        refused = "timestamp records not in ascending \"" __QUARKDB_TS_KEY__ "\" order";
        break;
      }
      s->restoreLastTs = timestamp;
      String stored;
      dbUtils->serializeTimestampRecord(object, timestamp, stored);
      ok = writer.writeJsonLine(stored);
    } else {
      ok = writer.writeRecord(doc);
    }
    if (!ok) {
      break;
    }
    s->restoreCrc = DBUtils::crc32(s->restoreCrc, line.c_str(), line.length());
    s->restoreCrc = DBUtils::crc32(s->restoreCrc, "\n", 1);
    s->restoreCount++;
  }
  if (!writer.close()) {
    ok = false;
  }
  if (refused != NULL) {
    Serial.println("ERROR: Sync snapshot refused, " + String(refused) + ", restore aborted ->" + s->name);
    abortRestore(s);
    return false;
  }
  if (!ok) {
    Serial.println("ERROR: Sync snapshot too large or not writable, restore aborted ->" + s->name);
    abortRestore(s);
    return false;
  }
  if (!last) {
    s->restoreChunk++;
    return true;
  }
  // Integrity check before anything local is touched: the last chunk must
  // carry the CRC-32 and document count of the whole snapshot
  if (!msg["crc"].is<unsigned long>() || !msg["count"].is<long>()) {
    Serial.println("ERROR: Sync snapshot without checksum, restore discarded ->" + s->name);
    abortRestore(s);
    return false;
  }
  if (msg["crc"].as<unsigned long>() != s->restoreCrc || msg["count"].as<long>() != s->restoreCount) {
    Serial.println("ERROR: Sync snapshot checksum mismatch, restore discarded ->" + s->name);
    abortRestore(s);
    return false;
  }
  dbUtils->recoverList(s->name);
  if (cacheManager != NULL) {
    cacheManager->invalidate(s->name);
  }
  if (s->cloudOnly) {
    // The metadata goes first: after a reset in between, the list is one
    // whose file is gone, which is restored again. The other way round it
    // would be a local list that is not synced
    s->inst = s->restoreInst;
    if (!oplog->save(s)) {
      s->inst = "";
      abortRestore(s);
      return false;
    }
    s->cloudOnly = false;
  }
  if (!installRestored(s, restoreFile)) {
    Serial.println("ERROR: Sync could not install snapshot ->" + s->name);
    abortRestore(s);
    return false;
  }
  s->format = s->restoreFormat;
  // The memory copy was dropped above; a cached list stays enabled and is
  // loaded again by its next access. Only plain lists can be cached
  if (cacheManager != NULL) {
    if (s->format != QUARKDB_SYNC_FORMAT_JSON) {
      cacheManager->removeList(s->name);
    } else if (s->restoreCached && !cacheManager->isEnabled(s->name)) {
      cacheManager->enableList(s->name);
    } else {
      cacheManager->restoreMarker(s->name);
    }
  }
  // Changes made locally while the restore was pending are not lost: their
  // oplog entries are set aside and applied to the restored copy below
  long localSeq = s->seq >= 0 ? s->seq : 0;
  long fromSeq = s->restoreFromSeq < 0 ? localSeq : s->restoreFromSeq;
  s->restoreFromSeq = -1;
  String replayFile = dbUtils->getReplayFileName(s->name);
  String logFile = dbUtils->getOplogFileName(s->name);
  if (SPIFFS.exists(replayFile)) {
    SPIFFS.remove(replayFile);
  }
  bool replay = localSeq > fromSeq && SPIFFS.exists(logFile) && SPIFFS.rename(logFile, replayFile);
  oplog->clearLog(s->name);
  s->inst = s->restoreInst;
  // The cloud's position is the "seq" its snapshot carried. A snapshot
  // without one says nothing about it: the device keeps counting from its
  // own seq and asks the cloud (below), instead of starting at 0 and
  // publishing ops the cloud would take for old ones
  bool seqKnown = s->restoreSeq >= 0;
  s->seq = seqKnown ? s->restoreSeq : localSeq;
  s->history = "";
  s->lost = false;
  oplog->raiseRowIds(s, s->restoreMaxRowId);
  oplog->save(s);
  DBOplog::forgetSent(s);  // acks for the previous instance no longer apply
  s->cloudSeq = seqKnown ? s->seq : -1;
  s->state = seqKnown ? QUARK_SYNC_IN_SYNC : QUARK_SYNC_UNKNOWN;
  s->restoreMid = 0;
  s->restoreChunk = 0;
  s->restoreBytes = 0;
  s->restoreAuto = false;
  s->autoRestoreFailed = false;
  Serial.println("Sync: list restored from cloud ->" + s->name);
  if (localSeq > fromSeq) {
    int replayed = replay ? replayLocalChanges(s->name, replayFile, fromSeq) : 0;
    if (replayed < localSeq - fromSeq) {
      Serial.println("WARN: Sync could replay only " + String(replayed) + " of " + String(localSeq - fromSeq) +
                     " local changes made during the restore ->" + s->name);
    }
  }
  if (!seqKnown) {
    Serial.println("WARN: Sync snapshot carried no \"seq\", asking the cloud for its position ->" + s->name);
    if (s->state == QUARK_SYNC_UNKNOWN && online()) {
      sendQuery(s);  // a replayed change may already have asked
    }
  }
  return true;
}

// Replaces the list file with the staged one and makes the timestamp marker
// match its form. Ordered so that a power loss never leaves records that are
// not sorted by "_ts" marked as a timestamp list: at worst a list whose type
// was changing is found as a plain one. On failure the old list is kept.
bool DBSyncManager::installRestored(SyncListState* s, const String& restoreFile) {
  bool toTimestamp = s->restoreFormat == QUARKDB_SYNC_FORMAT_TIMESTAMP;
  bool wasTimestamp = dbUtils->isTimestampList(s->name);
  String markerFile = dbUtils->getTimestampMarkerFileName(s->name);
  String newFile = dbUtils->getNewFileName(s->name);
  if (toTimestamp && !wasTimestamp && listMissing(s->name)) {
    // No records the marker could be wrong about: it can go first
    if (!dbUtils->clearTimestampState(s->name)) {
      return false;
    }
    if (SPIFFS.rename(restoreFile, newFile)) {
      return dbUtils->installNewFile(s->name);
    }
    SPIFFS.remove(markerFile);
    return false;
  }
  if (wasTimestamp) {
    // Its cached state describes the old file
    if (toTimestamp ? !dbUtils->clearTimestampState(s->name) : !SPIFFS.remove(markerFile)) {
      return false;
    }
  }
  if (!SPIFFS.rename(restoreFile, newFile)) {
    if (wasTimestamp && !toTimestamp) {
      dbUtils->clearTimestampState(s->name);  // still a timestamp list
    }
    return false;
  }
  if (toTimestamp && !wasTimestamp && !dbUtils->clearTimestampState(s->name)) {
    SPIFFS.remove(newFile);
    return false;
  }
  return dbUtils->installNewFile(s->name);
}

// Applies the oplog entries after fromSeq, set aside in replayFile, to the
// restored list through the normal write path: each becomes a new entry of
// the adopted instance and is published like any other change. Returns the
// number of entries applied (refused ones, e.g. a list full, are counted).
int DBSyncManager::replayLocalChanges(const String& listName, const String& replayFile, long fromSeq) {
  int replayed = 0;
  File file = SPIFFS.open(replayFile, "r");
  if (!file) {
    return 0;
  }
  if (writeProcessor == NULL) {
    file.close();
    SPIFFS.remove(replayFile);
    return 0;
  }
  while (file.available()) {
    String line = file.readStringUntil('\n');
    line.trim();
    long seq = DBOplog::parseSeq(line);
    if (seq <= fromSeq) {
      continue;
    }
    JsonDocument entry;
    if (deserializeJson(entry, line)) {
      continue;  // torn line
    }
    String op = entry["op"] | "";
    String selector;
    // Not the ids in "sel": the restored records have others
    if (!entry["q"].isNull()) {
      serializeJson(entry["q"], selector);
    } else if (!entry["sel"].isNull() && entry["sel"][__QUARKDB_ROW_ID_KEY__].isNull()) {
      serializeJson(entry["sel"], selector);  // logged by an older version
    }
    JsonObject doc = entry["doc"].as<JsonObject>();
    if (op == "add" && !doc.isNull()) {
      writeProcessor->addRecord(listName, &doc);
    } else if (op == "update" && !doc.isNull() && selector.length() > 0) {
      writeProcessor->updateRecords(listName, selector, &doc);
    } else if (op == "delete" && selector.length() > 0) {
      writeProcessor->deleteRecords(listName, selector);
    } else {
      continue;
    }
    replayed++;
  }
  file.close();
  SPIFFS.remove(replayFile);
  if (replayed > 0) {
    Serial.println("Sync: replayed " + String(replayed) + " local change(s) on the restored list ->" + listName);
  }
  return replayed;
}

// MQTT topic filter matching: "+" matches one level, "#" the rest
bool DBSyncManager::topicMatches(const char* filter, const char* topic) {
  if (filter == NULL || topic == NULL) {
    return false;
  }
  while (*filter != 0) {
    if (*filter == '#') {
      return true;
    }
    if (*filter == '+') {
      while (*topic != 0 && *topic != '/') {
        topic++;
      }
      filter++;
      continue;
    }
    if (*topic == 0) {
      // "a/#" also matches "a"
      return filter[0] == '/' && filter[1] == '#' && filter[2] == 0;
    }
    if (*filter != *topic) {
      return false;
    }
    filter++;
    topic++;
  }
  return *topic == 0;
}

// ------------------------------------------------- cloud import/export ----

void DBSyncManager::setHttpClient(QuarkHttpClient* http) {
  bool wasEnabled = cloudTask.isEnabled();
  cloudTask.setHttpClient(http);
  if (cloudTask.isEnabled() != wasEnabled) {
    notifyConfigChanged();
  }
}

bool DBSyncManager::processCloudTask() {
  return cloudTask.process();
}

bool DBSyncManager::getCloudTaskInfo(JsonDocument* info) {
  return cloudTask.getInfo(info);
}

void DBSyncManager::removeCloudTaskLeftovers() {
  cloudTask.removeLeftovers();
}

bool DBSyncManager::cloudConnected() {
  return transportConnected();
}

const QuarkSyncConfig& DBSyncManager::getConfig() {
  return config;
}

size_t DBSyncManager::availableStorage() {
  size_t usedSpiffs = 0;
  size_t availableSpiffs = 0;
  size_t totalSpiffs = 0;
  uint32_t freeHeap = 0;
  readStorageStats(usedSpiffs, availableSpiffs, totalSpiffs, freeHeap);
  return availableSpiffs;
}

bool DBSyncManager::publishTask(JsonDocument& fields) {
  JsonDocument message;
  message["__quarkdb__msg__"] = true;
  message["type"] = "task";
  message["mid"] = newMid();
  for (JsonPair field : fields.as<JsonObject>()) {
    message[field.key()] = field.value();
  }
  String payload;
  serializeJson(message, payload);
  return publishPayload(payload);
}
