// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// Cloud import/export tasks ("pushExport", "pushImport") reported to the real
// cloud. The file is served and taken by a dummy HTTP server at dummy URLs
// (MockHttpClient, no network), and the command is handed to the device as if
// the cloud had sent it. Real are the "task" stage messages the cloud
// receives, and the sync of the lists an import changes.
//
// The cloud does not answer a stage message, so a test checks that the device
// handed them to the broker in order and that the cloud still answers after.
#include "live_cloud_helpers.h"

#include <MockHttpClient.h>

static const char* const kFileUrl = "https://files.example.com/db.dm";
static const char* const kUploadUrl = "https://files.example.com/upload";
static const char* const kUser = "file-user";
static const char* const kPass = "file-secret";

class LiveCloudTask : public LiveCloudTest {
 protected:
  void SetUp() override {
    LiveCloudTest::SetUp();
    if (HasFatalFailure()) return;
    config.taskChunkBytes = 64;  // several stages for small archives
    ASSERT_TRUE(enableSync());
    http.requireAuth(kUser, kPass);
    ASSERT_TRUE(db.enableCloudTasks(&http));
  }

  // Task ids are as unique as list names, so runs differ in the cloud's log
  static std::string idFor(const String& list, const char* suffix = "") { return "task-" + list.str() + suffix; }

  // The command as the cloud has to send it; no lists: all of them
  bool command(const char* type, const std::string& id, const std::string& url, const std::vector<String>& lists = {},
               const char* pass = kPass) {
    JsonDocument m;
    m["__quarkdb__msg__"] = true;
    m["type"] = type;
    m["taskId"] = id;
    m["url"] = url;
    m["user"] = kUser;
    m["pass"] = pass;
    for (auto& list : lists) m["lists"].add(list.str());
    std::string text;
    serializeJson(m, text);
    return db.handleMessage(config.subscribeTopic.c_str(), String(text));
  }

  // loop() until the task ended
  void runTask() {
    for (int i = 0; i < 2000; i++) {
      loopOnce();
      if (!db.processCloudTask()) return;
    }
    FAIL() << "the task does not end";
  }

  std::vector<JsonDocument> stages(const std::string& id) {
    std::vector<JsonDocument> out;
    for (auto& m : sent("task", "")) {
      if (m["taskId"] == id) out.push_back(m);
    }
    return out;
  }

  // init, progress with growing bytes, one "done" with everything
  void expectDone(const std::string& id, const char* task, size_t size, int lists) {
    auto all = stages(id);
    ASSERT_GE(all.size(), 4u) << "init, several progress, done";
    long bytes = 0;
    for (size_t i = 0; i < all.size(); i++) {
      SCOPED_TRACE("stage " + std::to_string(i));
      const char* stage = i == 0 ? "init" : i + 1 == all.size() ? "done" : "progress";
      EXPECT_EQ(all[i]["__quarkdb__msg__"], true);
      EXPECT_EQ(all[i]["task"], task);
      EXPECT_EQ(all[i]["stage"], stage);
      EXPECT_GE(all[i]["bytes"].as<long>(), bytes);
      EXPECT_EQ(all[i]["total"].as<long>(), i == 0 ? -1L : static_cast<long>(size));
      if (i > 0) {
        EXPECT_GT(all[i]["mid"].as<long>(), all[i - 1]["mid"].as<long>());
      }
      bytes = all[i]["bytes"].as<long>();
    }
    EXPECT_EQ(bytes, static_cast<long>(size));
    EXPECT_EQ(all.back()["lists"], lists);
  }

  // Ended with this error, after at most an init and some progress
  void expectError(const std::string& id, const char* error, int httpStatus = 0) {
    auto all = stages(id);
    ASSERT_FALSE(all.empty());
    EXPECT_EQ(all.back()["stage"], "error");
    EXPECT_EQ(all.back()["error"], error);
    EXPECT_EQ(all.back()["http"] | 0, httpStatus);
    for (size_t i = 0; i + 1 < all.size(); i++) EXPECT_NE(all[i]["stage"], "error");
  }

  // The broker handles a connection's messages in order: once the cloud
  // answers a later query, it was handed every stage and still works
  void expectCloudStillAnswers(const String& list) {
    EXPECT_TRUE(cloudStatus(list).answered) << "no answer after the task messages (" << socket.link() << ")" << wireReport(socket);
    EXPECT_TRUE(mqtt.connected()) << "the broker closed the connection";
  }

  // Exports the lists (all if none are given) and serves the upload for import
  std::string exportAndServe(const std::string& id, const std::vector<String>& lists = {}) {
    EXPECT_TRUE(command("pushExport", id, kUploadUrl, lists));
    runTask();
    std::string archive = http.uploaded(kUploadUrl);
    EXPECT_FALSE(archive.empty());
    EXPECT_EQ(http.uploadTotal(kUploadUrl), archive.size());
    http.serve(kFileUrl, archive);
    return archive;
  }

  MockHttpClient http;
};

class LiveCloudTaskForms : public LiveCloudTask, public ::testing::WithParamInterface<Form> {};
QUARKDB_EVERY_FORM(LiveCloudTaskForms);

// The way back to an earlier state: the cloud must end up with it as well
TEST_P(LiveCloudTaskForms, ExportedListIsImportedAndSynced) {
  const String list = newList();
  ASSERT_NO_FATAL_FAILURE(createSynced(list, GetParam()));
  addThree(list);
  ASSERT_NO_FATAL_FAILURE(sync(list));
  const Strings before = deviceDocs(list);
  ASSERT_EQ(before.size(), 3u);

  const std::string archive = exportAndServe(idFor(list, "-out"), {list});
  expectDone(idFor(list, "-out"), "pushExport", archive.size(), 1);
  EXPECT_EQ(state(list), "insync") << "an export changes nothing";
  expectCloudMatches(list);

  ASSERT_EQ(db.deleteRecords(list, R"({"name":"b"})"), 1);
  ASSERT_TRUE(add(list, R"({"_ts":4000,"name":"d"})"));
  expectCloudMatches(list);
  ASSERT_NE(deviceDocs(list), before);

  clearMessages();
  ASSERT_TRUE(command("pushImport", idFor(list, "-in"), kFileUrl, {list}));
  runTask();
  expectDone(idFor(list, "-in"), "pushImport", archive.size(), 1);
  EXPECT_EQ(deviceDocs(list), before);
  EXPECT_GE(sentCount("snapshot", list), 1u);
  ASSERT_TRUE(waitForState(list, "insync")) << state(list);
  expectCloudMatches(list);
}

// Without "lists" the archive replaces the whole database
TEST_F(LiveCloudTask, FullImportDropsTheListsTheArchiveLacks) {
  const String first = newList(), second = newList(), later = newList();
  createSynced(first);
  createSynced(second, Form::Compact);
  addThree(first);
  addThree(second);
  ASSERT_NO_FATAL_FAILURE(sync({first, second}));
  const Strings before = deviceDocs(first);
  const std::string archive = exportAndServe(idFor(first, "-out"));
  expectDone(idFor(first, "-out"), "pushExport", archive.size(), 2);

  createSynced(later);
  addThree(later);
  ASSERT_EQ(db.deleteRecords(first, "{}"), 3);
  ASSERT_NO_FATAL_FAILURE(sync({first, second, later}));
  expectCloudMatches(later);

  ASSERT_TRUE(command("pushImport", idFor(first, "-in"), kFileUrl));
  runTask();
  expectDone(idFor(first, "-in"), "pushImport", archive.size(), 2);
  EXPECT_EQ(deviceDocs(first), before);
  EXPECT_EQ(db.getRecordCount(later), -1);
  expectCloudMatches(first);
  expectCloudMatches(second);
  expectCloudHasNoCopy(later);
}

TEST_F(LiveCloudTask, ImportOfSomeListsKeepsTheOthers) {
  const String chosen = newList(), other = newList();
  createSynced(chosen);
  createSynced(other);
  addThree(chosen);
  addThree(other);
  ASSERT_NO_FATAL_FAILURE(sync({chosen, other}));
  exportAndServe(idFor(chosen, "-out"));
  ASSERT_TRUE(add(chosen, R"({"name":"goes away"})"));
  ASSERT_TRUE(add(other, R"({"name":"stays"})"));
  ASSERT_TRUE(command("pushImport", idFor(chosen, "-in"), kFileUrl, {chosen}));
  runTask();
  EXPECT_EQ(stages(idFor(chosen, "-in")).back()["lists"], 1);
  EXPECT_EQ(deviceDocs(chosen).size(), 3u);
  EXPECT_EQ(deviceDocs(other).size(), 4u);
  expectCloudMatches(chosen);
  expectCloudMatches(other);
}

// Every failure is reported, changes nothing, and leaves the device ready
TEST_F(LiveCloudTask, FailuresAreReportedAndChangeNothing) {
  const String list = newList();
  createSynced(list);
  addThree(list);
  ASSERT_NO_FATAL_FAILURE(sync(list));
  std::string archive = exportAndServe(idFor(list, "-out"));
  archive[archive.size() / 2] ^= 0x20;
  http.serve("https://files.example.com/damaged.dm", archive);
  const Strings rows = deviceRows(list);

  struct Case { const char *id, *type; std::string url; std::vector<String> lists; const char *pass, *error; int status; };
  const Case cases[] = {
      {"-404", "pushImport", "https://files.example.com/none.dm", {}, kPass, "http", 404},
      {"-401", "pushImport", kFileUrl, {}, "wrong", "http", 401},
      {"-up401", "pushExport", kUploadUrl, {}, "wrong", "http", 401},
      {"-damaged", "pushImport", "https://files.example.com/damaged.dm", {}, kPass, "import", 0},
      {"-notinfile", "pushImport", kFileUrl, {"nosuchlist"}, kPass, "import", 0},
      {"-nolist", "pushExport", kUploadUrl, {"nosuchlist"}, kPass, "export", 0},
      {"-nohttps", "pushImport", "http://files.example.com/db.dm", {}, kPass, "badRequest", 0},
  };
  for (auto& c : cases) {
    SCOPED_TRACE(c.id);
    ASSERT_TRUE(command(c.type, idFor(list, c.id), c.url, c.lists, c.pass));
    runTask();
    expectError(idFor(list, c.id), c.error, c.status);
  }
  EXPECT_EQ(deviceRows(list), rows);
  expectCloudStillAnswers(list);
  expectCloudMatches(list);
  ASSERT_TRUE(command("pushImport", idFor(list, "-in"), kFileUrl));
  runTask();
  EXPECT_EQ(stages(idFor(list, "-in")).back()["stage"], "done");
  expectCloudMatches(list);
}

TEST_F(LiveCloudTask, SecondTaskIsBusyAndTheFirstGoesOn) {
  const String list = newList();
  createSynced(list);
  addThree(list);
  ASSERT_NO_FATAL_FAILURE(sync(list));
  ASSERT_TRUE(command("pushExport", idFor(list, "-1"), kUploadUrl));
  ASSERT_TRUE(db.processCloudTask());
  ASSERT_TRUE(command("pushExport", idFor(list, "-2"), "https://files.example.com/second"));
  expectError(idFor(list, "-2"), "busy");
  runTask();
  expectDone(idFor(list, "-1"), "pushExport", http.uploaded(kUploadUrl).size(), 1);
  EXPECT_EQ(stages(idFor(list, "-2")).size(), 1u);
  EXPECT_TRUE(http.uploaded("https://files.example.com/second").empty());
  expectCloudStillAnswers(list);
}

// HTTP errors and a lost connection to the file server are retried
TEST_F(LiveCloudTask, InterruptedTransfersAreCompleted) {
  const String list = newList();
  createSynced(list);
  addThree(list);
  ASSERT_NO_FATAL_FAILURE(sync(list));
  const Strings before = deviceDocs(list);
  http.failNext(2, 503);
  const std::string archive = exportAndServe(idFor(list, "-out"));
  expectDone(idFor(list, "-out"), "pushExport", archive.size(), 1);
  ASSERT_EQ(db.deleteRecords(list, "{}"), 3);
  http.dropAfter(50);
  ASSERT_TRUE(command("pushImport", idFor(list, "-in"), kFileUrl));
  runTask();
  EXPECT_EQ(stages(idFor(list, "-in")).back()["stage"], "done");
  EXPECT_EQ(deviceDocs(list), before);
  expectCloudMatches(list);
}

// The task waits for the cloud, so no stage is missing after a reconnect
TEST_F(LiveCloudTask, TaskPausesWhileTheCloudIsOffline) {
  const String list = newList();
  createSynced(list);
  addThree(list);
  ASSERT_NO_FATAL_FAILURE(sync(list));
  const std::string archive = exportAndServe(idFor(list, "-out"));
  ASSERT_EQ(db.deleteRecords(list, "{}"), 3);
  expectCloudMatches(list);
  ASSERT_TRUE(command("pushImport", idFor(list, "-in"), kFileUrl));
  ASSERT_TRUE(db.processCloudTask());
  goOffline();
  const size_t stagesBefore = stages(idFor(list, "-in")).size();
  const size_t requestsBefore = http.requests().size();
  for (int i = 0; i < 20; i++) ASSERT_TRUE(db.processCloudTask());
  EXPECT_EQ(stages(idFor(list, "-in")).size(), stagesBefore);
  EXPECT_EQ(http.requests().size(), requestsBefore);
  ASSERT_NO_FATAL_FAILURE(sync(list));
  runTask();
  expectDone(idFor(list, "-in"), "pushImport", archive.size(), 1);
  EXPECT_EQ(deviceDocs(list).size(), 3u);
  expectCloudMatches(list);
}

TEST_F(LiveCloudTask, FileServerLoginIsNotSentToTheCloud) {
  const String list = newList();
  createSynced(list);
  addThree(list);
  ASSERT_NO_FATAL_FAILURE(sync(list));
  exportAndServe(idFor(list, "-out"));
  ASSERT_TRUE(command("pushImport", idFor(list, "-bad"), kFileUrl, {}, "wrong-secret"));
  runTask();
  for (auto& m : transport.sent) {
    std::string text;
    serializeJson(m, text);
    for (const char* secret : {kUser, kPass, "wrong-secret"}) EXPECT_EQ(text.find(secret), std::string::npos) << text;
  }
  expectCloudStillAnswers(list);
}
