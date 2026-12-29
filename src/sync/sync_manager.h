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

// Cloud backup protocol. The device is the master copy; the cloud keeps a
// snapshot of each synced list and applies the deltas the device publishes.
//
// Every message is a JSON object on a single topic pair and carries "type",
// "list" and "inst" (the list instance id). Every message the device
// publishes also carries a unique numeric message id "mid"; the cloud
// correlates its answers to it.
//
// Every list form is synced the same way. Plain JSON and compact lists look
// the same to the cloud (documents as JSON); messages about a timestamp list
// also carry "ts":true and its ops follow the timestamp list rules:
//   add     stores the doc at its "_ts", replacing a record with that "_ts"
//   update  without "_ts" in "doc": each match keeps its own "_ts" and gets
//           the doc's other fields; with "_ts": the single match moves to
//           that "_ts" (replacing a record already there)
//   delete  as for any list
// The cloud learns the type of a list from the "type" of its "listConfig"
// entry in the dbStatus reports ("jsonl", "cached", "compact", "timestamp").
// It sends the type back as "listType" in chunk 0 of a restore: the list is
// then restored as that type, whatever the local list is.
// A timestamp snapshot lists its records in ascending "_ts" order, "_ts"
// first; a restore into a timestamp list must too (ascending, unique, valid
// "_ts" and at least one other field) or it is refused. A restore
// without a "listType" keeps the local list's form. It is refused when it
// holds more than maxRecords documents.
//
// Device -> cloud (publishTopic)
//   {"type":"query","list":"cfg","inst":"a1","seq":12,"mid":101}
//       asks what the cloud holds; sent by syncCloud() and before the first
//       push after a change. "inst" is "" for a deleted list (tombstone)
//   {"type":"op","list":"cfg","inst":"a1","seq":13,"mid":102,"op":"add","doc":{..}}   (+ "ts":true)
//       one oplog entry ("add", "update" with "sel"+"doc"+"n", "delete"
//       with "sel"+"n", or "drop" once the list was deleted)
//   {"type":"snapshot","list":"cfg","inst":"a1","seq":13,"mid":103,"i":0,"last":true,"docs":[..],"crc":3421780262,"count":7}
//       full copy in chunks of at most maxPayloadBytes; chunk 0 replaces
//       the cloud copy, "last" commits it at "seq". The last chunk carries
//       the integrity check of the whole snapshot: "count" documents and
//       "crc", the CRC-32 (zlib) of every document in compact JSON form
//       followed by "\n", in order
//   {"type":"restore","list":"cfg","inst":"a1","seq":13,"mid":104}
//       asks the cloud to send its copy as "snapshot" chunks
//
//   {"type":"queryLists","mid":105}
//       which lists does the cloud hold? Sent by the first syncCloud() after
//       a boot (and by the next one if a list could not be restored); sent
//       again up to __QUARKDB_SYNC_QUERY_BACKOFF_MAX__ times without an answer
//
// Cloud -> device (subscribeTopic)
//   {"type":"cloudLists","mid":105,"i":0,"last":true,"lists":[{"list":"cfg","inst":"a1","seq":12,"listType":"jsonl"}]}
//       answer to "queryLists", in chunks of at most maxInboundBytes, each
//       with the "mid" of the question. A list the device also has, or has
//       deleted, is settled by its own "query"; one whose sync was switched
//       off here is left alone; any other is only in the cloud and restored
//   {"type":"status","list":"cfg","inst":"a1","seq":10,"mid":101}
//       answer to the query with that "mid" (authoritative), inst "" means
//       no copy. Only acted on while the device is waiting for exactly that
//       answer (state QUERIED and "mid" equal to the open query); a status
//       for an earlier query, or an unsolicited one, is ignored. The cloud
//       instance is classified against what the device remembers for the
//       list name:
//         current id          -> push the missing ops, or a snapshot when
//                                they rolled over; if the local file was
//                                lost and created again, restoreOnMismatch
//                                decides (see unknown id)
//         id in the history   -> the device deleted it on purpose: never
//                                restore, push a snapshot ("drop" if the
//                                list no longer exists)
//         unknown id          -> another list of that name, a wiped flash:
//                                pull it with restoreOnMismatch (the
//                                default), otherwise push a snapshot
//       A list whose file is gone (and was not created again) is pulled in
//       both cases: there is nothing local to lose
//       Local changes made while a restore is pending are replayed on the
//       restored copy and published as ops of the adopted instance
//         no copy             -> push a snapshot
//   {"type":"ack","list":"cfg","mid":102}
//       acknowledges the "op" or final "snapshot" chunk published with that
//       "mid". The device maps it back to the seq it carried and moves the
//       known cloud position forward, never backwards, so acks may arrive
//       in any order. Unknown mids are ignored; never triggers a resend
//   {"type":"request","list":"cfg","inst":"a1","from":34,"to":45}
//       the cloud found a gap and asks for a range: the device replays from
//       "from" or sends a snapshot when its oplog no longer starts that far
//       back. Served at most once per minCloudRequestIntervalMs per list
//   {"type":"snapshot",...,"mid":104,...,"crc":..,"count":..}   same shape
//       as above, answer to "restore" and carrying its "mid" in every chunk;
//       only accepted while that restore is pending, in order, up to
//       maxRestoreBytes and within restoreTimeoutMs. The staged copy only
//       replaces the local list if the "crc" and "count" of the last chunk
//       match what was staged; otherwise the restore is discarded
//   {"type":"getReport"}
//       asks the device to immediately publish a chunked "dbStatus" report
//       with storage, syncConfig, coreConfig and listConfig (without data).
//       No report is sent while "queryLists" is open or a list only the cloud
//       has is being restored, see reportHeld(); it follows right after
//   {"type":"pushImport",...} / {"type":"pushExport",...}
//       cloud import/export task over HTTP(S), answered with "task"
//       messages (stages init, progress, done or error); see cloud_task.h
//
// Defensive rules: nothing here loops or retries by itself. Every outbound
// message is caused by a local change, by syncCloud(), or by exactly one
// inbound message the device asked for (or a throttled "request"). Inbound
// payloads above maxInboundBytes are dropped before parsing.
#ifndef QUARK_DB_SYNC_MANAGER_H
#define QUARK_DB_SYNC_MANAGER_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include "../QuarkTransport.h"
#include "../reader/read_processor.h"
#include "../cache/cache_manager.h"
#include "../utils/db_utils.h"
#include "../writer/write_listener.h"
#include "sync_config.h"
#include "oplog.h"
#include "cloud_task.h"
#include "../writer/write_processor.h"

class DBSyncManager : public DBWriteListener {
  private:
    DBOplog* oplog;
    DBReadProcessor* readProcessor;
    DBCacheManager* cacheManager;
    DBCloudTask cloudTask;
    DBWriteProcessor* writeProcessor;
    DBUtils* dbUtils;
    QuarkTransport* transport;
    QuarkSyncConfig config;
    bool enabled;
    unsigned long nextMid;
    int maxRecords;
    int maxRecordSize;
    int maxListCount;
    int maxCachedList;
    int maxCacheRecordsSize;
    unsigned long lastReportAt;
    // "queryLists": the answer awaited, its next chunk and the retries
    uint8_t listsState;
    unsigned long listsMid;
    unsigned long listsAskedAt;
    long listsChunk;
    uint8_t listsRetries;
    bool hasConnected;        // true once connected; before that, setup keeps the 30s initial delay
    bool reportDeferred;      // a "getReport" waits until reportHeld() ends
    bool pendingConfigReport; // a post-connect config change waits for reconnect/reportStatus
    void markConnected();
    void notifyConfigChanged();
    bool reportHeld();
    bool processMessage(const char* topic, const String& payload);
    unsigned long newMid();
    bool transportConnected();
    bool online();
    size_t payloadLimit();
    bool publishPayload(const String& payload);
    bool publish(const String& payload);
    String header(const char* type, const String& listName, const String& inst, unsigned long mid);
    uint8_t listFormat(const String& listName);
    long highestRowId(const String& listName);
    bool installRestored(SyncListState* state, const String& restoreFile);
    String statusHeader(long chunk, unsigned long mid);
    String statusMetaJson();
    String listStatusJson(const String& listName);
    bool sendStatusReport();
    bool sendQuery(SyncListState* state);
    bool answersOpenQuery(SyncListState* state, unsigned long mid);
    unsigned long queryRetryWait(SyncListState* state);
    void retryQueries();
    // inst, timestamp: of the cloud's copy, for a list only the cloud has
    bool sendRestore(SyncListState* state, const String& inst = "", bool timestamp = false);
    bool sendQueryLists();
    bool handleCloudLists(JsonObject msg);
    void restoreCloudOnly(JsonObject entry);
    bool listMissing(const String& listName);
    bool sendDrop(SyncListState* state, const String& inst);
    int pushPending(SyncListState* state);
    int pushSnapshot(SyncListState* state);
    bool restoreAllowed(SyncListState* state);
    bool autoRestore(SyncListState* state, const char* reason, long cloudSeq);
    int replayLocalChanges(const String& listName, const String& replayFile, long fromSeq);
    bool handleStatus(SyncListState* state, JsonObject msg);
    bool handleRequest(SyncListState* state, JsonObject msg);
    bool handleAck(SyncListState* state, JsonObject msg);
    bool handleSnapshot(SyncListState* state, JsonObject msg);
    void abortRestore(SyncListState* state);
    void checkRestoreTimeout(SyncListState* state);
    bool settled(SyncListState* state);
    void afterLocalChange(const String& listName, long seq);
  public:
    DBSyncManager();
    ~DBSyncManager();
    void init(DBOplog* oplog, DBReadProcessor* readProcessor = NULL, DBCacheManager* cacheManager = NULL,
              DBWriteProcessor* writeProcessor = NULL);
    void setCoreConfig(int maxRecords, int maxRecordSize, int maxListCount = __QUARKDB_MAX_LIST_COUNT__);
    void setCacheConfig(int maxCachedList, int maxCacheRecordsSize);
    bool enableSync(QuarkTransport* transport, const QuarkSyncConfig& config);
    void disableSync();
    bool isSyncEnabled();
    bool enableListSync(String listName, QuarkListSyncOptions options);
    bool disableListSync(String listName);
    bool isListSyncEnabled(String listName);
    int syncCloud();
    bool reportStatus();
    bool isQuarkDBMessage(const char* topic, const String& payload);
    bool handleMessage(const char* topic, const String& payload);
    int restoreFromCloud(String listName);
    bool getSyncInfo(String listName, JsonDocument* info);
    // ---- cloud import/export tasks (see cloud_task.h) ----
    void setHttpClient(QuarkHttpClient* http);
    bool processCloudTask();
    bool getCloudTaskInfo(JsonDocument* info);
    void removeCloudTaskLeftovers();
    // Publishes {"__quarkdb__msg__":true,"type":"task","mid":..} plus
    // the given fields, whether or not list sync is enabled
    bool publishTask(JsonDocument& fields);
    bool cloudConnected();
    const QuarkSyncConfig& getConfig();
    // Free SPIFFS bytes
    static size_t availableStorage();
    // MQTT topic filter match with "+" and "#" wildcards
    static bool topicMatches(const char* filter, const char* topic);
    // DBWriteListener
    void onRecordAdded(const String& listName, const String& docJson);
    void onRecordsUpdated(const String& listName, const String& rowIds, const String& selectorJson, const String& docJson, int count);
    void onRecordsDeleted(const String& listName, const String& rowIds, const String& selectorJson, int count);
    long nextRowId(const String& listName);
    void useRowIds(const String& listName, int count);
    void onListDeleted(const String& listName);
    void onListCreated(const String& listName);
    void onListReplaced(const String& listName);
};

#endif
