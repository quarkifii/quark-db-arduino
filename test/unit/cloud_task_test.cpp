// The MIT License (MIT)
//
// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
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

// Cloud import/export tasks: "pushImport" downloads an archive over HTTP(S)
// in Range chunks and imports it, "pushExport" exports and uploads it in
// Content-Range chunks; both report init / progress / done or error on the
// publish topic (see src/sync/cloud_task.h). The server is MockHttpClient.
#include "cloud_test_helpers.h"

#include <MockHttpClient.h>

#include <string>
#include <vector>

class CloudTaskTest : public CloudSyncTest {
 protected:
  static constexpr const char* kFileUrl = "https://files.example.com/db.dm";
  static constexpr const char* kUploadUrl = "https://files.example.com/upload";
  static constexpr const char* kTaskFile = "/qdb_task.bin";

  void SetUp() override {
    CloudSyncTest::SetUp();
    http.reset();
    config.taskChunkBytes = 64;  // several chunks for the small test archives
    ASSERT_TRUE(enableSync());
    ASSERT_TRUE(db.enableCloudTasks(&http));
    ASSERT_TRUE(mqtt.connect("esp-1"));
  }

  // Two lists, "a" (JSON, 3 records) and "b" (compact, 2 records)
  void seedLists() {
    ASSERT_TRUE(db.createList("a"));
    ASSERT_TRUE(add("a", R"({"name":"alice","age":30})"));
    ASSERT_TRUE(add("a", R"({"name":"bob","age":43})"));
    ASSERT_TRUE(add("a", R"({"name":"carol","age":46})"));
    ASSERT_TRUE(db.createList("b", true));
    ASSERT_TRUE(add("b", R"({"name":"dave","age":24})"));
    ASSERT_TRUE(add("b", R"({"name":"erin","age":36})"));
  }

  // exportAll of the current DB, served at kFileUrl; returns the archive
  std::string serveArchive() {
    EXPECT_TRUE(db.exportAll("/src.dm"));
    std::string archive = SPIFFS.readRaw("/src.dm");
    SPIFFS.remove("/src.dm");
    http.serve(kFileUrl, archive);
    return archive;
  }

  // Changes every list so an import is visible
  void scribble() {
    ASSERT_EQ(db.deleteRecords("a", "{}"), 3);
    ASSERT_TRUE(add("a", R"({"name":"zed"})"));
    ASSERT_TRUE(add("b", R"({"name":"yan"})"));
    ASSERT_TRUE(db.createList("c"));
    ASSERT_TRUE(add("c", R"({"name":"xia"})"));
  }

  static std::string task(const char* type, const std::string& id, const std::string& url,
                          const std::string& extra = "") {
    return std::string("{\"__quarkdb__msg__\":true,\"type\":\"") + type + "\",\"taskId\":\"" + id + "\",\"url\":\"" +
           url + "\"" + extra + "}";
  }
  bool pushImport(const std::string& id, const std::string& extra = "", const std::string& url = kFileUrl) {
    return cloudSends(task("pushImport", id, url, extra));
  }
  bool pushExport(const std::string& id, const std::string& extra = "", const std::string& url = kUploadUrl) {
    return cloudSends(task("pushExport", id, url, extra));
  }

  // Runs the task to its end; returns the number of processCloudTask() calls
  int runTask(int maxSteps = 1000) {
    int steps = 0;
    while (db.processCloudTask() && ++steps < maxSteps) {
    }
    return steps;
  }

  // Published "task" messages, optionally only those of one task id
  std::vector<JsonDocument> taskMessages(const std::string& id = "") {
    std::vector<JsonDocument> out;
    for (size_t i = 0; i < publishedCount(); i++) {
      JsonDocument doc = message(i);
      if (doc["type"] != "task") continue;
      if (!id.empty() && doc["taskId"].as<std::string>() != id) continue;
      out.push_back(doc);
    }
    return out;
  }
  std::vector<std::string> stages(const std::string& id) {
    std::vector<std::string> out;
    for (auto& m : taskMessages(id)) out.push_back(m["stage"].as<std::string>());
    return out;
  }
  JsonDocument last(const std::string& id) {
    auto msgs = taskMessages(id);
    if (msgs.empty()) {
      ADD_FAILURE() << "no task message for " << id;
      return JsonDocument();
    }
    return msgs.back();
  }
  std::string lastError(const std::string& id) {
    JsonDocument m = last(id);
    EXPECT_EQ(m["stage"], "error");
    return m["error"].as<std::string>();
  }
  // init, progress at least once, then exactly one terminal stage
  void expectLifecycle(const std::string& id, const std::string& terminal) {
    auto s = stages(id);
    ASSERT_GE(s.size(), 2u);
    EXPECT_EQ(s.front(), "init");
    EXPECT_EQ(s.back(), terminal);
    for (size_t i = 1; i + 1 < s.size(); i++) EXPECT_EQ(s[i], "progress") << "stage #" << i;
  }

  Names namesIn(const String& list) { return findNames(list, "{}"); }

  MockHttpClient http;
};

// --------------------------------------------------------------- import ----

TEST_F(CloudTaskTest, FullImportReplacesEveryListAndReportsStages) {
  seedLists();
  std::string archive = serveArchive();
  scribble();
  ASSERT_TRUE(pushImport("t1"));
  EXPECT_EQ(stages("t1"), std::vector<std::string>{"init"});
  runTask();
  expectLifecycle("t1", "done");
  JsonDocument done = last("t1");
  EXPECT_EQ(done["task"], "pushImport");
  EXPECT_EQ(done["lists"], 2);
  EXPECT_EQ(done["bytes"].as<size_t>(), archive.size());
  EXPECT_EQ(done["total"].as<size_t>(), archive.size());
  EXPECT_EQ(namesIn("a"), (Names{"alice", "bob", "carol"}));
  EXPECT_EQ(namesIn("b"), (Names{"dave", "erin"}));
  EXPECT_EQ(db.getRecordCount("c"), -1) << "a full import replaces every list";
  EXPECT_FALSE(SPIFFS.exists(kTaskFile));
  // One Range request per chunk, in order, without gaps
  size_t chunks = (archive.size() + 63) / 64;
  ASSERT_EQ(http.requestCount("GET"), chunks);
  for (size_t i = 0; i < chunks; i++) {
    EXPECT_EQ(http.requests()[i].from, i * 64);
    EXPECT_EQ(http.requests()[i].to, i * 64 + 63);
  }
}

TEST_F(CloudTaskTest, ProgressReportsBytesSoFar) {
  seedLists();
  std::string archive = serveArchive();
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  auto msgs = taskMessages("t1");
  size_t previous = 0;
  for (auto& m : msgs) {
    if (m["stage"] != "progress") continue;
    size_t bytes = m["bytes"].as<size_t>();
    EXPECT_GT(bytes, previous);
    EXPECT_EQ(m["total"].as<size_t>(), archive.size());
    previous = bytes;
  }
  EXPECT_EQ(previous, archive.size());
}

TEST_F(CloudTaskTest, SubsetImportReplacesOnlyTheNamedLists) {
  seedLists();
  serveArchive();
  scribble();
  ASSERT_TRUE(pushImport("t1", ",\"lists\":[\"a\"]"));
  runTask();
  expectLifecycle("t1", "done");
  EXPECT_EQ(last("t1")["lists"], 1);
  EXPECT_EQ(namesIn("a"), (Names{"alice", "bob", "carol"}));
  EXPECT_EQ(namesIn("b"), (Names{"dave", "erin", "yan"})) << "b is in the archive but not in the subset";
  EXPECT_EQ(namesIn("c"), (Names{"xia"})) << "lists outside the archive are kept";
}

TEST_F(CloudTaskTest, SubsetImportCreatesAMissingList) {
  seedLists();
  serveArchive();
  ASSERT_TRUE(db.deleteList("b"));
  ASSERT_TRUE(pushImport("t1", ",\"lists\":[\"b\"]"));
  runTask();
  expectLifecycle("t1", "done");
  EXPECT_EQ(namesIn("b"), (Names{"dave", "erin"}));
  EXPECT_TRUE(db.isListCached("b") == false);
}

TEST_F(CloudTaskTest, SubsetNameMissingFromArchiveFailsAndChangesNothing) {
  seedLists();
  serveArchive();
  scribble();
  ASSERT_TRUE(pushImport("t1", ",\"lists\":[\"a\",\"nothere\"]"));
  runTask();
  expectLifecycle("t1", "error");
  EXPECT_EQ(lastError("t1"), "import");
  EXPECT_EQ(namesIn("a"), (Names{"zed"}));
  EXPECT_FALSE(SPIFFS.exists(kTaskFile));
}

TEST_F(CloudTaskTest, CorruptedArchiveFailsWithImportAndKeepsLists) {
  seedLists();
  std::string archive = serveArchive();
  archive[archive.size() / 2] ^= 0x5A;
  http.serve(kFileUrl, archive);
  scribble();
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  EXPECT_EQ(lastError("t1"), "import");
  EXPECT_EQ(namesIn("a"), (Names{"zed"}));
  EXPECT_EQ(namesIn("c"), (Names{"xia"}));
}

TEST_F(CloudTaskTest, CorruptionOutsideTheSubsetIsStillDetected) {
  seedLists();
  std::string archive = serveArchive();
  // The last section is "b"'s; damage it and import only "a"
  archive[archive.size() - 12] ^= 0x5A;
  http.serve(kFileUrl, archive);
  scribble();
  ASSERT_TRUE(pushImport("t1", ",\"lists\":[\"a\"]"));
  runTask();
  EXPECT_EQ(lastError("t1"), "import");
  EXPECT_EQ(namesIn("a"), (Names{"zed"}));
}

TEST_F(CloudTaskTest, NotAnArchiveFailsWithImport) {
  seedLists();
  http.serve(kFileUrl, std::string(200, 'x'));
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  EXPECT_EQ(lastError("t1"), "import");
  EXPECT_EQ(namesIn("a"), (Names{"alice", "bob", "carol"}));
}

// --------------------------------------------------------------- export ----

TEST_F(CloudTaskTest, FullExportUploadsTheSameBytesAsALocalExport) {
  seedLists();
  ASSERT_TRUE(db.exportAll("/ref.dm"));
  std::string reference = SPIFFS.readRaw("/ref.dm");
  ASSERT_TRUE(pushExport("t2"));
  runTask();
  expectLifecycle("t2", "done");
  EXPECT_EQ(http.uploaded(kUploadUrl), reference);
  EXPECT_EQ(http.uploadTotal(kUploadUrl), reference.size());
  JsonDocument done = last("t2");
  EXPECT_EQ(done["task"], "pushExport");
  EXPECT_EQ(done["lists"], 2);
  EXPECT_EQ(done["bytes"].as<size_t>(), reference.size());
  EXPECT_FALSE(SPIFFS.exists(kTaskFile));
  // Content-Range chunks, in order
  size_t chunks = (reference.size() + 63) / 64;
  ASSERT_EQ(http.requestCount("POST"), chunks);
  for (size_t i = 0; i < chunks; i++) {
    EXPECT_EQ(http.requests()[i].from, i * 64);
    EXPECT_EQ(http.requests()[i].total, reference.size());
  }
}

TEST_F(CloudTaskTest, SubsetExportCarriesOnlyTheNamedLists) {
  seedLists();
  ASSERT_TRUE(pushExport("t2", ",\"lists\":[\"b\"]"));
  runTask();
  expectLifecycle("t2", "done");
  EXPECT_EQ(last("t2")["lists"], 1);
  // Round trip: wipe the DB and import what was uploaded
  ASSERT_TRUE(db.removeAllLists());
  http.serve(kFileUrl, http.uploaded(kUploadUrl));
  ASSERT_TRUE(pushImport("t3"));
  runTask();
  expectLifecycle("t3", "done");
  EXPECT_EQ(namesIn("b"), (Names{"dave", "erin"}));
  EXPECT_EQ(db.getRecordCount("a"), -1);
}

TEST_F(CloudTaskTest, ExportOfAMissingListFailsWithExport) {
  seedLists();
  ASSERT_TRUE(pushExport("t2", ",\"lists\":[\"a\",\"ghost\"]"));
  runTask();
  expectLifecycle("t2", "error");
  EXPECT_EQ(lastError("t2"), "export");
  EXPECT_EQ(http.requestCount("POST"), 0u);
  EXPECT_FALSE(SPIFFS.exists(kTaskFile));
}

TEST_F(CloudTaskTest, ExportWithoutListsStillUploadsAnEmptyArchive) {
  ASSERT_TRUE(pushExport("t2"));
  runTask();
  expectLifecycle("t2", "done");
  EXPECT_EQ(last("t2")["lists"], 0);
  EXPECT_GT(http.uploaded(kUploadUrl).size(), 0u);
}

// ------------------------------------------------------- HTTP problems ----

TEST_F(CloudTaskTest, FailingChunksAreRetried) {
  seedLists();
  serveArchive();
  scribble();
  http.failNext(2, 503);
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  expectLifecycle("t1", "done");
  EXPECT_EQ(namesIn("a"), (Names{"alice", "bob", "carol"}));
}

TEST_F(CloudTaskTest, ExhaustedDownloadRetriesFailWithTheHttpStatus) {
  seedLists();
  serveArchive();
  scribble();
  http.failNext(100, 503);
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  expectLifecycle("t1", "error");
  JsonDocument error = last("t1");
  EXPECT_EQ(error["error"], "http");
  EXPECT_EQ(error["http"], 503);
  EXPECT_EQ(http.requestCount("GET"), static_cast<size_t>(config.taskRetries + 1));
  EXPECT_EQ(namesIn("a"), (Names{"zed"}));
  EXPECT_FALSE(SPIFFS.exists(kTaskFile));
}

TEST_F(CloudTaskTest, WrongCredentialsFailWith401) {
  seedLists();
  serveArchive();
  http.requireAuth("dev", "right");
  ASSERT_TRUE(pushImport("t1", ",\"user\":\"dev\",\"pass\":\"wrong\""));
  runTask();
  EXPECT_EQ(lastError("t1"), "http");
  EXPECT_EQ(last("t1")["http"], 401);
}

TEST_F(CloudTaskTest, ExhaustedUploadRetriesFailWithTheHttpStatus) {
  seedLists();
  http.failNext(100, 500);
  ASSERT_TRUE(pushExport("t2"));
  runTask();
  expectLifecycle("t2", "error");
  EXPECT_EQ(last("t2")["error"], "http");
  EXPECT_EQ(last("t2")["http"], 500);
  EXPECT_FALSE(SPIFFS.exists(kTaskFile));
}

TEST_F(CloudTaskTest, UploadAcceptsAny2xx) {
  seedLists();
  http.setUploadStatus(204);
  ASSERT_TRUE(pushExport("t2"));
  runTask();
  expectLifecycle("t2", "done");
}

TEST_F(CloudTaskTest, DroppedConnectionResumesFromWhatArrived) {
  seedLists();
  std::string archive = serveArchive();
  scribble();
  http.dropAfter(10);
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  expectLifecycle("t1", "done");
  EXPECT_EQ(namesIn("a"), (Names{"alice", "bob", "carol"}));
  EXPECT_EQ(http.requests()[1].from, 10u) << "the next request starts where the file ends";
}

TEST_F(CloudTaskTest, ServerWithoutRangeSupportSendsEverythingAtOnce) {
  seedLists();
  serveArchive();
  scribble();
  http.ignoreRange();
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  expectLifecycle("t1", "done");
  EXPECT_EQ(http.requestCount("GET"), 1u);
  EXPECT_EQ(namesIn("a"), (Names{"alice", "bob", "carol"}));
}

TEST_F(CloudTaskTest, WholeBodyWithoutLengthIsTakenAsIs) {
  seedLists();
  serveArchive();
  http.ignoreRange();
  http.omitLength();
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  expectLifecycle("t1", "done");
}

TEST_F(CloudTaskTest, RangeReplyWithoutTotalFailsWithSize) {
  seedLists();
  serveArchive();
  http.hideTotal();
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  EXPECT_EQ(lastError("t1"), "size");
}

TEST_F(CloudTaskTest, ShiftedRangeIsRetriedThenFails) {
  seedLists();
  serveArchive();
  http.shiftRange();
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  EXPECT_EQ(lastError("t1"), "http");
  EXPECT_EQ(last("t1")["http"], QUARK_HTTP_BAD_RANGE);
}

TEST_F(CloudTaskTest, FileLargerThanTaskMaxBytesFailsWithSize) {
  config.taskMaxBytes = 100;
  ASSERT_TRUE(enableSync());
  seedLists();
  serveArchive();
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  EXPECT_EQ(lastError("t1"), "size");
  EXPECT_EQ(http.requestCount("GET"), 1u) << "refused as soon as the size is known";
}

TEST_F(CloudTaskTest, NotEnoughFlashFailsWithSpace) {
  seedLists();
  std::string archive = serveArchive();
  SPIFFS.setTotalBytes(SPIFFS.usedBytes() + 70);
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  EXPECT_EQ(lastError("t1"), "space");
}

TEST_F(CloudTaskTest, FlashFillingUpDuringDownloadFailsWithStorage) {
  seedLists();
  serveArchive();
  ASSERT_TRUE(pushImport("t1"));
  SPIFFS.failWriteAfter(0);
  runTask();
  EXPECT_EQ(lastError("t1"), "storage");
  SPIFFS.unlimitedWrites();
  EXPECT_EQ(namesIn("a"), (Names{"alice", "bob", "carol"}));
}

TEST_F(CloudTaskTest, ServerLyingAboutTheTotalFails) {
  seedLists();
  std::string archive = serveArchive();
  http.lieAboutTotal(static_cast<long>(archive.size()) + 10);
  ASSERT_TRUE(pushImport("t1"));
  runTask();
  expectLifecycle("t1", "error");
  EXPECT_EQ(lastError("t1"), "http");
  EXPECT_EQ(last("t1")["http"], 416);
  EXPECT_EQ(namesIn("a"), (Names{"alice", "bob", "carol"}));
}

// ------------------------------------------------------ task handling ----

TEST_F(CloudTaskTest, SecondTaskWhileBusyIsRefusedWithBusy) {
  seedLists();
  serveArchive();
  ASSERT_TRUE(pushImport("t1"));
  ASSERT_TRUE(pushExport("t2"));
  EXPECT_EQ(stages("t2"), std::vector<std::string>{"error"});
  EXPECT_EQ(lastError("t2"), "busy");
  EXPECT_EQ(last("t2")["task"], "pushExport");
  runTask();
  expectLifecycle("t1", "done");
  // Idle again: a new task is accepted
  ASSERT_TRUE(pushExport("t3"));
  runTask();
  expectLifecycle("t3", "done");
}

TEST_F(CloudTaskTest, BadRequestsAreRefusedWithoutAnyHttpRequest) {
  seedLists();
  serveArchive();
  const std::vector<std::string> bad = {
      task("pushImport", "b1", "ftp://files.example.com/db.dm"),
      task("pushImport", "b2", "http://files.example.com/db.dm"),
      task("pushImport", "b3", ""),
      task("pushImport", "b4", kFileUrl, ",\"lists\":[]"),
      task("pushImport", "b5", kFileUrl, ",\"lists\":[\"bad name!\"]"),
      task("pushImport", "b6", kFileUrl, ",\"lists\":[\"a\",\"a\"]"),
      task("pushImport", "b7", kFileUrl, ",\"lists\":\"a\""),
      task("pushExport", "b8", kUploadUrl, ",\"user\":5"),
      task("pushExport", "b9", kUploadUrl, ",\"pass\":\"" + std::string(200, 'p') + "\""),
      task("pushExport", std::string(65, 'i'), kUploadUrl),
      "{\"__quarkdb__msg__\":true,\"type\":\"pushExport\",\"taskId\":\"b10\"}",
  };
  for (auto& msg : bad) {
    clearPublished();
    EXPECT_TRUE(cloudSends(msg)) << msg;
    ASSERT_EQ(taskMessages().size(), 1u) << msg;
    EXPECT_EQ(taskMessages()[0]["stage"], "error") << msg;
    EXPECT_EQ(taskMessages()[0]["error"], "badRequest") << msg;
    EXPECT_FALSE(db.processCloudTask()) << msg;
  }
  EXPECT_TRUE(http.requests().empty());
}

TEST_F(CloudTaskTest, MissingTaskIdIsRefusedWithAnEmptyId) {
  ASSERT_TRUE(cloudSends("{\"__quarkdb__msg__\":true,\"type\":\"pushImport\",\"url\":\"https://x/y\"}"));
  auto msgs = taskMessages();
  ASSERT_EQ(msgs.size(), 1u);
  EXPECT_EQ(msgs[0]["taskId"], "");
  EXPECT_EQ(msgs[0]["error"], "badRequest");
}

TEST_F(CloudTaskTest, PlainHttpNeedsAllowHttp) {
  config.allowHttp = true;
  ASSERT_TRUE(enableSync());
  seedLists();
  std::string archive = serveArchive();
  http.serve("http://files.example.com/db.dm", archive);
  ASSERT_TRUE(pushImport("t1", "", "http://files.example.com/db.dm"));
  runTask();
  expectLifecycle("t1", "done");
}

TEST_F(CloudTaskTest, UrlPrefixRestrictsWhereTasksMayGo) {
  config.taskUrlPrefix = "https://files.example.com/";
  ASSERT_TRUE(enableSync());
  seedLists();
  serveArchive();
  ASSERT_TRUE(pushExport("t1", "", "https://evil.example.net/upload"));
  EXPECT_EQ(lastError("t1"), "badRequest");
  ASSERT_TRUE(pushImport("t2"));
  runTask();
  expectLifecycle("t2", "done");
}

TEST_F(CloudTaskTest, NoHttpClientMeansNotSupported) {
  ASSERT_TRUE(db.enableCloudTasks(nullptr) == false);
  ASSERT_TRUE(pushImport("t1"));
  EXPECT_EQ(lastError("t1"), "notSupported");
  EXPECT_FALSE(db.processCloudTask());
}

TEST_F(CloudTaskTest, CredentialsAreSentButNeverPublishedOrLogged) {
  seedLists();
  serveArchive();
  http.requireAuth("dev-user", "s3cr3t-Pa55");
  Serial.reset();
  ASSERT_TRUE(pushImport("t1", ",\"user\":\"dev-user\",\"pass\":\"s3cr3t-Pa55\""));
  JsonDocument info;
  ASSERT_TRUE(db.getCloudTaskInfo(&info));
  std::string infoText;
  serializeJson(info, infoText);
  EXPECT_EQ(infoText.find("s3cr3t"), std::string::npos);
  runTask();
  expectLifecycle("t1", "done");
  for (auto& r : http.requests()) {
    EXPECT_EQ(r.user, "dev-user");
    EXPECT_EQ(r.pass, "s3cr3t-Pa55");
  }
  for (size_t i = 0; i < publishedCount(); i++) {
    EXPECT_EQ(payload(i).find("s3cr3t"), std::string::npos) << payload(i);
  }
  EXPECT_EQ(Serial.output().find("s3cr3t"), std::string::npos);
}

TEST_F(CloudTaskTest, AtMostOneHttpRequestPerProcessCall) {
  seedLists();
  serveArchive();
  ASSERT_TRUE(pushImport("t1"));
  EXPECT_TRUE(http.requests().empty()) << "the MQTT callback only starts the task";
  size_t before = 0;
  while (db.processCloudTask()) {
    EXPECT_LE(http.requests().size(), before + 1);
    before = http.requests().size();
  }
}

TEST_F(CloudTaskTest, TaskPausesWhileOfflineAndResumes) {
  seedLists();
  serveArchive();
  ASSERT_TRUE(pushImport("t1"));
  mqtt.disconnect();
  EXPECT_TRUE(db.processCloudTask());
  EXPECT_TRUE(db.processCloudTask());
  EXPECT_TRUE(http.requests().empty());
  ASSERT_TRUE(mqtt.connect("esp-1"));
  runTask();
  expectLifecycle("t1", "done");
}

TEST_F(CloudTaskTest, TaskRunningTooLongFailsWithTimeout) {
  seedLists();
  serveArchive();
  ASSERT_TRUE(pushImport("t1"));
  ASSERT_TRUE(db.processCloudTask());
  advanceMillis(config.taskTimeoutMs);
  EXPECT_FALSE(db.processCloudTask());
  EXPECT_EQ(lastError("t1"), "timeout");
  EXPECT_FALSE(SPIFFS.exists(kTaskFile));
}

TEST_F(CloudTaskTest, TaskInfoFollowsTheTask) {
  seedLists();
  serveArchive();
  JsonDocument idle;
  ASSERT_TRUE(db.getCloudTaskInfo(&idle));
  EXPECT_EQ(idle["busy"], false);
  EXPECT_EQ(idle["step"], "idle");
  EXPECT_EQ(idle["httpClient"], true);
  ASSERT_TRUE(pushImport("t1"));
  ASSERT_TRUE(db.processCloudTask());
  JsonDocument running;
  ASSERT_TRUE(db.getCloudTaskInfo(&running));
  EXPECT_EQ(running["busy"], true);
  EXPECT_EQ(running["step"], "downloading");
  EXPECT_EQ(running["taskId"], "t1");
  EXPECT_EQ(running["bytes"], 64);
}

TEST_F(CloudTaskTest, TasksWorkWithSyncDisabledAndCarryTheDeviceId) {
  config.deviceId = "esp-1";
  ASSERT_TRUE(enableSync());
  db.disableSync();
  seedLists();
  ASSERT_TRUE(pushExport("t2"));
  runTask();
  expectLifecycle("t2", "done");
  EXPECT_EQ(last("t2")["dev"], "esp-1");
}

TEST_F(CloudTaskTest, TaskForAnotherDeviceIsIgnored) {
  config.deviceId = "esp-1";
  ASSERT_TRUE(enableSync());
  EXPECT_FALSE(cloudSends(task("pushExport", "t2", kUploadUrl, ",\"dev\":\"esp-2\"")));
  EXPECT_TRUE(taskMessages().empty());
}

TEST_F(CloudTaskTest, LeftoverStagingFileIsRemovedByInit) {
  SPIFFS.writeRaw(kTaskFile, "half a download");
  ASSERT_TRUE(db.init(QUARKDB_SPIFFS_FILE_TYPE));
  EXPECT_FALSE(SPIFFS.exists(kTaskFile));
}

TEST_F(CloudTaskTest, TaskChunkBytesBelowMinimumIsRejected) {
  config.taskChunkBytes = 16;
  EXPECT_FALSE(enableSync());
}

// ------------------------------------------------------ sync interplay ----

TEST_F(CloudTaskTest, ImportingASyncedListSendsItsSnapshot) {
  seedLists();
  serveArchive();
  ASSERT_TRUE(db.enableListSync("a"));
  ASSERT_EQ(db.syncCloud(), 1);
  ASSERT_TRUE(cloudSends(statusJson("a", inst("a"), 0)));
  ASSERT_EQ(state("a"), "insync");
  ASSERT_EQ(db.deleteRecords("a", "{}"), 3);
  long seqBefore = seq("a");
  clearPublished();
  ASSERT_TRUE(pushImport("t1", ",\"lists\":[\"a\"]"));
  runTask();
  expectLifecycle("t1", "done");
  EXPECT_GT(seq("a"), seqBefore);
  int snapshotDocs = 0;
  for (size_t i = 0; i < publishedCount(); i++) {
    JsonDocument m = message(i);
    if (m["type"] == "snapshot" && m["list"] == "a") snapshotDocs += m["docs"].as<JsonArray>().size();
  }
  EXPECT_EQ(snapshotDocs, 3) << "the cloud copy gets the imported records";
  EXPECT_EQ(cloudSeq("a"), seq("a"));
}

TEST_F(CloudTaskTest, LocalImportListOfASyncedListIsSyncedToo) {
  seedLists();
  ASSERT_TRUE(db.enableListSync("a"));
  ASSERT_EQ(db.syncCloud(), 1);
  ASSERT_TRUE(cloudSends(statusJson("a", inst("a"), 0)));
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"imported\"}\n");
  clearPublished();
  ASSERT_TRUE(db.importList("a", "/in.jsonl", false));
  auto t = types();
  EXPECT_NE(std::find(t.begin(), t.end(), "snapshot"), t.end());
  EXPECT_TRUE(oplogLines("a").empty());
}

TEST_F(CloudTaskTest, OfflineImportOfASyncedListIsSnapshottedOnReconnect) {
  seedLists();
  serveArchive();
  ASSERT_TRUE(db.enableListSync("a"));
  ASSERT_EQ(db.syncCloud(), 1);
  ASSERT_TRUE(cloudSends(statusJson("a", inst("a"), 0)));
  long cloudHad = seq("a");
  mqtt.disconnect();
  ASSERT_TRUE(db.importAll("/nope.dm") == false);
  ASSERT_TRUE(db.exportAll("/src.dm"));
  ASSERT_EQ(db.deleteRecords("a", "{}"), 3);
  ASSERT_TRUE(db.importAll("/src.dm"));
  ASSERT_TRUE(mqtt.connect("esp-1"));
  clearPublished();
  ASSERT_EQ(db.syncCloud(), 1);
  ASSERT_TRUE(cloudSends(statusJson("a", inst("a"), cloudHad)));
  auto t = types();
  EXPECT_NE(std::find(t.begin(), t.end(), "snapshot"), t.end());
}
