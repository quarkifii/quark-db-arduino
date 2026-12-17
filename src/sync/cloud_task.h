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

// Cloud import/export tasks, started by an MQTT message and carried out over
// HTTP(S) through a QuarkHttpClient.
//
// Cloud -> device (subscribeTopic)
//   {"type":"pushImport","taskId":"t42","url":"https://h/db.dm","user":"u","pass":"p","lists":["cfg"]}
//       download the archive (exportAll format) at url in chunks with HTTP
//       Range requests, then import it: without "lists" every list is
//       replaced as importAll() does; with "lists" only those are added or
//       replaced (importLists()) and every other list is kept
//   {"type":"pushExport","taskId":"t43","url":"https://h/upload","user":"u","pass":"p","lists":["cfg"]}
//       export every list (or only "lists") into an archive and upload it
//       in chunks, one POST per chunk with
//       "Content-Range: bytes <from>-<to>/<total>"
//   "user"/"pass" are HTTP Basic credentials (optional). They are kept in RAM
//   for the task only: never logged, published or written to flash.
//
// Device -> cloud (publishTopic), one "task" message per stage
//   {"type":"task","taskId":"t42","task":"pushImport","stage":"init","bytes":0,"total":-1}
//   {"type":"task",...,"stage":"progress","bytes":4096,"total":10240}   after every chunk
//   {"type":"task",...,"stage":"done","bytes":10240,"total":10240,"lists":2}
//   {"type":"task",...,"stage":"error","error":"http","http":404,"bytes":4096,"total":10240}
// "done" and "error" end the task; nothing follows them. Error codes:
//   busy          another task is running (reported for the new taskId only)
//   badRequest    missing/invalid taskId, url, credentials or list names
//   notSupported  no HTTP client attached (QuarkDB::enableCloudTasks)
//   http          a chunk still failed after QuarkSyncConfig::taskRetries
//   size          file larger than taskMaxBytes, or of unknown/wrong size
//   space         not enough free SPIFFS space for the download
//   storage       the staging file could not be written or read
//   memory        no heap for the upload buffer
//   import        the downloaded archive was refused (nothing was changed)
//   export        the export failed (e.g. a list does not exist)
//   timeout       the task ran longer than taskTimeoutMs
//
// Only one task runs at a time. Nothing blocks in the MQTT callback: the
// message only starts the task; QuarkDB::processCloudTask(), called from
// loop(), does at most one HTTP request per call and publishes the stage.
// While the MQTT connection is down the task pauses (its timeout still runs)
// so that the server always gets the stage messages.
#ifndef QUARK_DB_CLOUD_TASK_H
#define QUARK_DB_CLOUD_TASK_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>
#include "../QuarkHttpClient.h"
#include "../reader/read_processor.h"
#include "../writer/write_processor.h"
#include "sync_config.h"

class DBSyncManager;

class DBCloudTask {
  public:
    enum Step : uint8_t {
      IDLE = 0,
      DOWNLOADING = 1,
      IMPORTING = 2,
      EXPORTING = 3,
      UPLOADING = 4
    };
    DBCloudTask();
    ~DBCloudTask();
    DBCloudTask(const DBCloudTask&) = delete;
    DBCloudTask& operator=(const DBCloudTask&) = delete;
    // Forgets any running task (no file access)
    void init(DBSyncManager* sync, DBReadProcessor* readProcessor, DBWriteProcessor* writeProcessor);
    void setHttpClient(QuarkHttpClient* http);
    // Removes a staging file left by a task interrupted by a reset
    void removeLeftovers();
    // Starts a task from a "pushImport"/"pushExport" message. Publishes
    // "init", or "error" when the request is refused. True if handled.
    bool start(JsonObject msg, bool isImport);
    // One step of the running task. True while a task is running.
    bool process();
    bool busy();
    bool isEnabled() const;
    // State without credentials: busy, taskId, task, step, bytes, total
    bool getInfo(JsonDocument* info);
  private:
    DBSyncManager* sync;
    DBReadProcessor* readProcessor;
    DBWriteProcessor* writeProcessor;
    QuarkHttpClient* http;
    Step step;
    bool isImport;
    String taskId;
    String url;
    String user;
    String pass;
    std::vector<String> lists;
    bool subset;
    size_t bytes;
    long total;
    int failures;
    int lastStatus;
    int doneLists;
    unsigned long startedAt;
    uint8_t* buffer;
    size_t bufferSize;
    void reset();
    const char* taskName(bool importTask);
    bool publish(const char* stage, const char* error, int httpStatus, int listCount);
    bool publishFor(const String& id, bool importTask, const char* stage, const char* error);
    void fail(const char* error, int httpStatus = 0);
    void finish(int listCount);
    bool parseRequest(JsonObject msg, String* error);
    size_t fileSize();
    void stepDownload();
    void stepImport();
    void stepExport();
    void stepUpload();
};

#endif
