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

// Configuration of the cloud backup (sync) feature: the global settings
// passed to QuarkDB::enableSync() and the per list options passed to
// QuarkDB::enableListSync(). The transport itself is QuarkTransport.h.
#ifndef QUARK_DB_SYNC_CONFIG_H
#define QUARK_DB_SYNC_CONFIG_H
#include <Arduino.h>

// Per list oplog cap on flash. Oldest entries are dropped when exceeded.
#define __QUARKDB_DEFAULT_MAX_OPLOG_BYTES__  4096
// Largest MQTT payload the DB builds. Snapshots are split into chunks of at
// most this size. Must fit the MQTT client buffer (PubSubClient::setBufferSize).
#define __QUARKDB_DEFAULT_MAX_PAYLOAD_BYTES__  1024
// Number of lists that can have sync enabled at the same time
#define __QUARKDB_MAX_SYNC_LISTS__  8
// The sequence counter in "<list>.sync" is refreshed every this many changes;
// in between the last oplog line is the source of truth (saves a flash write per change)
#define __QUARKDB_SYNC_META_SAVE_EVERY__  32
// Record ids are reserved on flash this many at a time (one metadata write
// per that many new records); a reset skips what is left of a step
#define __QUARKDB_SYNC_ROW_ID_STEP__ 64
// Instance ids a list name remembers as deliberately deleted (oldest dropped first)
#define __QUARKDB_MAX_INSTANCE_HISTORY__  8
// Recently published (message id, seq) pairs kept per list to correlate acks
#define __QUARKDB_SYNC_ACK_WINDOW__  8
// Unanswered queries back off up to queryTimeoutMs * 2^this between retries
#define __QUARKDB_SYNC_QUERY_BACKOFF_MAX__  3
// Periodic interval for QuarkDB::reportStatus() status reports to the cloud
#define __QUARKDB_STATUS_REPORT_INTERVAL_MS__  30000UL

// Whether a list may be rewritten from the cloud copy automatically, when
// the answer to a query shows the cloud copy is the better one. Every list
// has an instance id ("inst"); the cloud copy only replaces the local list
// when it belongs to that same instance, unless QUARK_RESTORE_FORCE is set.
// An instance this device deleted on purpose is never restored.
// restoreFromCloud() is explicit and always honoured.
enum QuarkRestoreMode : int8_t {
  QUARK_RESTORE_INHERIT = -1,      // per list default: use QuarkSyncConfig::forceRestore / restoreOnMismatch
  QUARK_RESTORE_NEVER = 0,         // device is master: push a snapshot to the cloud
  QUARK_RESTORE_ON_MISMATCH = 1,   // restore when the cloud holds this list's own instance and the
                                   // local file was lost; any other instance gets a snapshot
  QUARK_RESTORE_FORCE = 2          // also restore when the cloud holds an instance this device has
                                   // no record of (e.g. the flash was wiped)
};

// Global sync configuration passed to QuarkDB::enableSync()
struct QuarkSyncConfig {
  String publishTopic;     // device -> cloud (ops, snapshots, queries)
  String subscribeTopic;   // cloud -> device (status, acks, snapshots); may use MQTT wildcards
  size_t maxOplogBytes = __QUARKDB_DEFAULT_MAX_OPLOG_BYTES__;
  size_t maxPayloadBytes = __QUARKDB_DEFAULT_MAX_PAYLOAD_BYTES__;
  bool restoreOnMismatch = false;  // default for lists using QUARK_RESTORE_INHERIT (QUARK_RESTORE_ON_MISMATCH)
  bool forceRestore = false;       // default for lists using QUARK_RESTORE_INHERIT (QUARK_RESTORE_FORCE, wins)
  // How long a list waits for the cloud "status" after a query before it
  // queries again (0 = wait until the next syncCloud()). The query is sent
  // again by reportStatus() (call it in loop()) or by the next change; each
  // retry without an answer doubles the wait, up to
  // 2^__QUARKDB_SYNC_QUERY_BACKOFF_MAX__ times this value
  unsigned long queryTimeoutMs = 30000;
  // ---- limits against a misbehaving cloud ----
  // Largest inbound message accepted (longer payloads are dropped unparsed)
  size_t maxInboundBytes = __QUARKDB_DEFAULT_MAX_PAYLOAD_BYTES__;
  // A restore is aborted once more than this many bytes were staged
  size_t maxRestoreBytes = 65536;
  // A restore whose chunks stop arriving is abandoned after this long
  unsigned long restoreTimeoutMs = 60000;
  // Cloud initiated "request" messages for one list are served at most once per interval
  unsigned long minCloudRequestIntervalMs = 5000;
  // ---- cloud import/export tasks ("pushImport" / "pushExport") ----
  // Bytes per HTTP request; one request per QuarkDB::processCloudTask()
  size_t taskChunkBytes = 2048;
  // Largest file a pushImport may download
  size_t taskMaxBytes = 262144;
  // A failing chunk is asked for again this many times before the task fails
  int taskRetries = 3;
  // A task still running after this long fails with "timeout"
  unsigned long taskTimeoutMs = 600000;
  // Accept plain "http://" task URLs (https only by default)
  bool allowHttp = false;
};

// Staging file of a cloud import/export task (outside the DB folder, at
// most 31 characters). Removed when the task ends and by QuarkDB::init().
#define __QUARKDB_TASK_FILE__  "/qdb_task.bin"
// Longest accepted task id and task URL
#define __QUARKDB_MAX_TASK_ID_LEN__  64
#define __QUARKDB_MAX_TASK_URL_LEN__  512

// Per list options passed to QuarkDB::enableListSync()
struct QuarkListSyncOptions {
  QuarkRestoreMode restore = QUARK_RESTORE_INHERIT;
};

#endif
