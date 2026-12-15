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

// Cloud import/export task implementation, see cloud_task.h for the messages
#include "cloud_task.h"
#include "sync_manager.h"
#include "../utils/db_utils.h"
#include "../utils/memory_utils.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif
#include <stdlib.h>

// Longest accepted HTTP user name and password
#define __QUARKDB_MAX_TASK_CREDENTIAL_LEN__  128

DBCloudTask::DBCloudTask() {
  sync = NULL;
  readProcessor = NULL;
  writeProcessor = NULL;
  http = NULL;
  buffer = NULL;
  bufferSize = 0;
  reset();
}

DBCloudTask::~DBCloudTask() {
  reset();
}

// Overwrites a secret before the String lets go of it
static void wipe(String& secret) {
  for (unsigned int i = 0; i < secret.length(); i++) {
    secret.setCharAt(i, '\0');
  }
  secret = "";
}

void DBCloudTask::reset() {
  step = IDLE;
  isImport = false;
  taskId = "";
  url = "";
  wipe(user);
  wipe(pass);
  lists.clear();
  subset = false;
  bytes = 0;
  total = -1;
  failures = 0;
  lastStatus = 0;
  doneLists = 0;
  startedAt = 0;
  free(buffer);
  buffer = NULL;
  bufferSize = 0;
}

void DBCloudTask::init(DBSyncManager* sync, DBReadProcessor* readProcessor, DBWriteProcessor* writeProcessor) {
  reset();
  this->sync = sync;
  this->readProcessor = readProcessor;
  this->writeProcessor = writeProcessor;
}

void DBCloudTask::setHttpClient(QuarkHttpClient* http) {
  this->http = http;
}

void DBCloudTask::removeLeftovers() {
  if (step == IDLE && SPIFFS.exists(__QUARKDB_TASK_FILE__)) {
    SPIFFS.remove(__QUARKDB_TASK_FILE__);
  }
}

bool DBCloudTask::busy() {
  return step != IDLE;
}

const char* DBCloudTask::taskName(bool importTask) {
  return importTask ? "pushImport" : "pushExport";
}

// One "task" message for the running task. listCount < 0 leaves "lists" out.
bool DBCloudTask::publish(const char* stage, const char* error, int httpStatus, int listCount) {
  JsonDocument fields;
  fields["taskId"] = taskId;
  fields["task"] = taskName(isImport);
  fields["stage"] = stage;
  fields["bytes"] = (unsigned long)bytes;
  fields["total"] = total;
  if (error != NULL) {
    fields["error"] = error;
  }
  if (httpStatus != 0) {
    fields["http"] = httpStatus;
  }
  if (listCount >= 0) {
    fields["lists"] = listCount;
  }
  return sync != NULL && sync->publishTask(fields);
}

// Refusal of a request that never became the running task
bool DBCloudTask::publishFor(const String& id, bool importTask, const char* stage, const char* error) {
  JsonDocument fields;
  fields["taskId"] = id;
  fields["task"] = taskName(importTask);
  fields["stage"] = stage;
  fields["error"] = error;
  return sync != NULL && sync->publishTask(fields);
}

// Ends the task with "error"; nothing follows
void DBCloudTask::fail(const char* error, int httpStatus) {
  Serial.println("Cloud task " + taskId + " failed: " + String(error));
  publish("error", error, httpStatus, -1);
  if (SPIFFS.exists(__QUARKDB_TASK_FILE__)) {
    SPIFFS.remove(__QUARKDB_TASK_FILE__);
  }
  reset();
}

// Ends the task with "done"
void DBCloudTask::finish(int listCount) {
  publish("done", NULL, 0, listCount);
  Serial.println("Cloud task " + taskId + " done");
  if (SPIFFS.exists(__QUARKDB_TASK_FILE__)) {
    SPIFFS.remove(__QUARKDB_TASK_FILE__);
  }
  reset();
}

size_t DBCloudTask::fileSize() {
  File file = SPIFFS.open(__QUARKDB_TASK_FILE__, "r");
  if (!file) {
    return 0;
  }
  size_t size = file.size();
  file.close();
  return size;
}

// Checks the message and fills the task fields; *error gets the code
bool DBCloudTask::parseRequest(JsonObject msg, String* error) {
  *error = "badRequest";
  const QuarkSyncConfig& config = sync->getConfig();
  if (taskId.length() == 0 || taskId.length() > __QUARKDB_MAX_TASK_ID_LEN__) {
    return false;
  }
  if (!msg["url"].is<const char*>()) {
    return false;
  }
  url = msg["url"].as<const char*>();
  if (url.length() == 0 || url.length() > __QUARKDB_MAX_TASK_URL_LEN__) {
    return false;
  }
  bool https = url.startsWith("https://");
  bool plain = url.startsWith("http://");
  if (!https && !(plain && config.allowHttp)) {
    Serial.println("ERROR: Cloud task URL must be https");
    return false;
  }
  if (config.taskUrlPrefix.length() > 0 && !url.startsWith(config.taskUrlPrefix)) {
    Serial.println("ERROR: Cloud task URL not allowed");
    return false;
  }
  for (int i = 0; i < 2; i++) {
    const char* key = i == 0 ? "user" : "pass";
    JsonVariant value = msg[key];
    if (value.isNull()) {
      continue;
    }
    if (!value.is<const char*>() || strlen(value.as<const char*>()) > __QUARKDB_MAX_TASK_CREDENTIAL_LEN__) {
      return false;
    }
    (i == 0 ? user : pass) = value.as<const char*>();
  }
  JsonVariant names = msg["lists"];
  if (!names.isNull()) {
    // An empty array is refused rather than read as "every list"
    if (!names.is<JsonArray>() || names.size() == 0 || names.size() > __QUARKDB_MAX_EXPORT_LISTS__) {
      return false;
    }
    DBUtils utils;
    for (JsonVariant name : names.as<JsonArray>()) {
      if (!name.is<const char*>() || !utils.validateListName(name.as<const char*>())) {
        return false;
      }
      String listName = name.as<const char*>();
      for (size_t i = 0; i < lists.size(); i++) {
        if (lists[i] == listName) {
          return false;
        }
      }
      lists.push_back(listName);
    }
    subset = true;
  }
  return true;
}

bool DBCloudTask::start(JsonObject msg, bool importTask) {
  String id = msg["taskId"].is<const char*>() ? String(msg["taskId"].as<const char*>()) : String("");
  if (http == NULL || readProcessor == NULL || writeProcessor == NULL) {
    publishFor(id, importTask, "error", "notSupported");
    return true;
  }
  if (step != IDLE) {
    publishFor(id, importTask, "error", "busy");
    return true;
  }
  reset();
  isImport = importTask;
  taskId = id;
  String error;
  if (!parseRequest(msg, &error)) {
    publishFor(id, importTask, "error", error.c_str());
    reset();
    return true;
  }
  startedAt = millis();
  if (isImport) {
    // An empty staging file the chunks are appended to
    File file = SPIFFS.open(__QUARKDB_TASK_FILE__, "w");
    if (!file) {
      fail("storage");
      return true;
    }
    file.close();
    step = DOWNLOADING;
  } else {
    step = EXPORTING;
  }
  Serial.println("Cloud task " + taskId + " started: " + taskName(isImport));
  publish("init", NULL, 0, -1);
  return true;
}

bool DBCloudTask::process() {
  if (step == IDLE || sync == NULL) {
    return false;
  }
  const QuarkSyncConfig& config = sync->getConfig();
  if (config.taskTimeoutMs > 0 && millis() - startedAt >= config.taskTimeoutMs) {
    fail("timeout");
    return false;
  }
  // Paused while offline so the server gets every stage message
  if (!sync->cloudConnected()) {
    return true;
  }
  switch (step) {
    case DOWNLOADING: stepDownload(); break;
    case IMPORTING: stepImport(); break;
    case EXPORTING: stepExport(); break;
    case UPLOADING: stepUpload(); break;
    default: break;
  }
  return step != IDLE;
}

// One Range request, appended to the staging file. What reached the file
// is a correct prefix of the resource whatever happened, so the next
// request always starts at the staging file's size.
void DBCloudTask::stepDownload() {
  const QuarkSyncConfig& config = sync->getConfig();
  size_t chunk = config.taskChunkBytes;
  File file = SPIFFS.open(__QUARKDB_TASK_FILE__, "a");
  if (!file) {
    fail("storage");
    return;
  }
  size_t written = 0;
  long reportedTotal = -1;
  int status = http->getRange(url.c_str(), user.c_str(), pass.c_str(), bytes, bytes + chunk - 1, file, &written, &reportedTotal);
  file.close();
  size_t have = fileSize();
  bool rangeReply = status == 206 || (status == 200 && bytes == 0);
  if (rangeReply && total < 0) {
    if (reportedTotal >= 0) {
      total = reportedTotal;
    } else if (status == 200 && have > 0) {
      total = (long)have;  // whole body without a length: it ended here
    }
    if (total >= 0) {
      if ((size_t)total > config.taskMaxBytes) {
        fail("size");
        return;
      }
      size_t available = DBSyncManager::availableStorage();
      if ((size_t)total > have && (size_t)total - have > available) {
        fail("space");
        return;
      }
    }
  }
  if (have > config.taskMaxBytes || (total >= 0 && have > (size_t)total)) {
    fail("size");
    return;
  }
  bool progressed = have > bytes;
  bytes = have;
  if (!progressed) {
    failures++;
    lastStatus = status;
    if (failures > config.taskRetries) {
      // A success status that brought nothing means the file did not grow
      bool storageProblem = status >= 200 && status < 300;
      fail(storageProblem ? "storage" : "http", storageProblem ? 0 : status);
    }
    return;
  }
  failures = 0;
  if (total < 0) {
    if (rangeReply) {
      fail("size");  // a range reply must say how large the file is
    }
    // else: part of a body arrived before the connection dropped; the next
    // request carries on from there and learns the total
    return;
  }
  publish("progress", NULL, 0, -1);
  if (bytes == (size_t)total) {
    step = IMPORTING;
  }
}

// The download is complete: import it as a local file
void DBCloudTask::stepImport() {
  int imported = subset ? writeProcessor->importLists(__QUARKDB_TASK_FILE__, lists)
                        : writeProcessor->importAll(__QUARKDB_TASK_FILE__);
  if (imported < 0) {
    fail("import");
    return;
  }
  finish(imported);
}

// Exports into the staging file and gets ready to upload it
void DBCloudTask::stepExport() {
  int exported = subset ? readProcessor->exportLists(__QUARKDB_TASK_FILE__, lists)
                        : readProcessor->exportAll(__QUARKDB_TASK_FILE__);
  if (exported < 0) {
    fail("export");
    return;
  }
  doneLists = exported;
  bytes = 0;
  total = (long)fileSize();
  if (total <= 0) {
    fail("storage");
    return;
  }
  size_t chunk = sync->getConfig().taskChunkBytes;
  if (!DBMemoryUtils::hasHeapRoom(chunk) || (buffer = (uint8_t*)malloc(chunk)) == NULL) {
    fail("memory");
    return;
  }
  bufferSize = chunk;
  step = UPLOADING;
  publish("progress", NULL, 0, -1);
}

// One chunk of the staging file, POSTed with its Content-Range
void DBCloudTask::stepUpload() {
  const QuarkSyncConfig& config = sync->getConfig();
  size_t length = (size_t)total - bytes;
  if (length > bufferSize) {
    length = bufferSize;
  }
  File file = SPIFFS.open(__QUARKDB_TASK_FILE__, "r");
  if (!file) {
    fail("storage");
    return;
  }
  bool loaded = file.seek(bytes) && file.readBytes((char*)buffer, length) == length;
  file.close();
  if (!loaded) {
    fail("storage");
    return;
  }
  int status = http->postChunk(url.c_str(), user.c_str(), pass.c_str(), bytes, (size_t)total, buffer, length);
  if (status < 200 || status >= 300) {
    failures++;
    lastStatus = status;
    if (failures > config.taskRetries) {
      fail("http", status);
    }
    return;
  }
  failures = 0;
  bytes += length;
  publish("progress", NULL, 0, -1);
  if (bytes == (size_t)total) {
    finish(doneLists);
  }
}

bool DBCloudTask::getInfo(JsonDocument* info) {
  if (info == NULL) {
    return false;
  }
  static const char* stepNames[] = {"idle", "downloading", "importing", "exporting", "uploading"};
  (*info)["busy"] = step != IDLE;
  (*info)["step"] = stepNames[step <= UPLOADING ? step : 0];
  if (step != IDLE) {
    (*info)["taskId"] = taskId;
    (*info)["task"] = taskName(isImport);
    (*info)["bytes"] = (unsigned long)bytes;
    (*info)["total"] = total;
    (*info)["failures"] = failures;
  }
  (*info)["httpClient"] = http != NULL;
  return true;
}
