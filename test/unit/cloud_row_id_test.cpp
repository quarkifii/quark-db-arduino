// The MIT License (MIT)
//
// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
//
// Record ids ("_idx", src/writer/row_ids.h): how records of a list with cloud
// backup are numbered, that the cloud is only ever told about changes by id,
// and that the ids stay out of everything a sketch sees.
#include <set>

#include "cloud_test_helpers.h"
#include "reader/list_reader.h"

namespace {

enum class Kind { Json, Compact, Timestamp, Cached };
const char* kindName(Kind kind) {
  return kind == Kind::Json ? "Json" : kind == Kind::Compact ? "Compact" : kind == Kind::Timestamp ? "Timestamp" : "Cached";
}

}  // namespace

class CloudRowIdTest : public CloudSyncTest {
 protected:
  using Rows = std::vector<std::pair<std::string, long>>;

  void create(Kind kind) {
    ASSERT_TRUE(kind == Kind::Timestamp ? db.createTimedList("data") : db.createList("data", kind == Kind::Compact));
    ASSERT_TRUE(kind != Kind::Cached || db.enableCachedList("data"));
  }
  void online() {
    ASSERT_EQ(connectAndSync(), 1);
    ASSERT_TRUE(cloudSends(statusJson("data", inst("data"), seq("data"))));
    ASSERT_EQ(state("data"), "insync");
    clearPublished();
  }
  void createOnline(Kind kind) {
    create(kind);
    ASSERT_TRUE(enableSync());
    ASSERT_TRUE(db.enableListSync("data"));
    online();
  }
  void addNamed(const std::string& name, long ts) {
    ASSERT_TRUE(add("data", ("{\"_ts\":" + std::to_string(ts) + ",\"name\":\"" + name + "\"}").c_str()));
  }
  // name and id of every stored record; 0 for one without id
  Rows rows() {
    Rows out;
    DBListReader reader;
    if (!reader.open(String(listPath("data").c_str()), 4096)) return out;
    JsonDocument record;
    int status;
    while ((status = reader.next(&record, NULL)) != QUARKDB_RECORD_END) {
      if (status == QUARKDB_RECORD_OK) out.push_back({record["name"].as<std::string>(), record["_idx"] | 0L});
    }
    reader.close();
    return out;
  }
  std::string cli(const std::string& line) {
    size_t before = Serial.output().size();
    Serial.feed(line + "\n");
    db.processSerialCommand();
    return Serial.output().substr(before);
  }
  std::string sel(size_t i) {
    std::string out;
    serializeJson(message(i)["sel"], out);
    return out;
  }
};

class CloudRowIdKinds : public CloudRowIdTest, public ::testing::WithParamInterface<Kind> {};

INSTANTIATE_TEST_SUITE_P(Kinds, CloudRowIdKinds, ::testing::Values(Kind::Json, Kind::Compact, Kind::Timestamp, Kind::Cached),
                         [](const ::testing::TestParamInfo<Kind>& p) { return kindName(p.param); });

TEST_P(CloudRowIdKinds, ChangesAreSentByIdAndRecordsKeepTheirs) {
  createOnline(GetParam());
  addNamed("a", 1000);
  addNamed("b", 2000);
  addNamed("c", 3000);
  EXPECT_EQ(rows(), (Rows{{"a", 1}, {"b", 2}, {"c", 3}}));
  for (size_t i = 0; i < 3; i++) EXPECT_EQ(message(i)["doc"]["_idx"].as<long>(), (long)i + 1);
  clearPublished();
  ASSERT_EQ(update("data", R"({"name":{"$eleMatch":{"$eq":"x"}}})", R"({"name":"x"})"), 0);
  ASSERT_EQ(update("data", R"({"name":"b"})", R"({"name":"b1"})"), 1);
  ASSERT_EQ(db.deleteRecords("data", R"({"name":"a"})"), 1);
  ASSERT_EQ(update("data", "{}", R"({"name":"all"})"), 2);
  ASSERT_EQ(publishedCount(), 3u);
  EXPECT_EQ(sel(0), R"({"_idx":{"$in":[2]}})");
  EXPECT_EQ(sel(1), R"({"_idx":{"$in":[1]}})");
  EXPECT_EQ(sel(2), R"({"_idx":{"$in":[2,3]}})");
  for (size_t i = 0; i < 3; i++) EXPECT_FALSE(message(i)["q"].is<JsonObject>()) << payload(i);
  EXPECT_EQ(rows(), (Rows{{"all", 2}, {"all", 3}}));
}

TEST_P(CloudRowIdKinds, IdsStayOutOfReadsAndExports) {
  createOnline(GetParam());
  addNamed("a", 1000);
  addNamed("b", 2000);
  ASSERT_EQ(update("data", R"({"name":"b"})", R"({"name":"b1"})"), 1);
  JsonDocument result;
  ASSERT_EQ(db.getRecords("data", "{}", &result), 2);
  ASSERT_EQ(db.getRecords("data", R"({"name":"b1"})", &result), 1);
  std::string text;
  serializeJson(result, text);
  EXPECT_EQ(text.find("_idx"), std::string::npos) << text;
  EXPECT_NE(text.find("b1"), std::string::npos) << text;
  if (GetParam() == Kind::Timestamp) {
    JsonDocument range;
    ASSERT_EQ(db.getRecords("data", "{}", 0, 9000, false, &range), 2);
    EXPECT_TRUE(range[0]["_idx"].isUnbound());
  }
  EXPECT_EQ(cli("QUARKDB>db.data.find({})").find("_idx"), std::string::npos);
  ASSERT_TRUE(db.exportList("data", "/out.jsonl", false));
  ASSERT_TRUE(db.exportList("data", "/out.qdb", true));
  ASSERT_TRUE(db.exportAll("/all.dm"));
  for (const char* file : {"/out.jsonl", "/out.qdb", "/all.dm"}) {
    EXPECT_EQ(SPIFFS.readRaw(file).find("_idx"), std::string::npos) << file;
  }
  EXPECT_EQ(rows(), (Rows{{"a", 1}, {"b1", 2}}));
}

TEST_P(CloudRowIdKinds, AnIdIsNeverUsedTwice) {
  createOnline(GetParam());
  std::set<long> seen;
  long ts = 1;
  for (int boot = 0; boot < 4; boot++) {
    for (int i = 0; i < 40; i++) {
      addNamed("r", ts++);
      const long id = rows().back().second;
      EXPECT_GT(id, 0);
      EXPECT_TRUE(seen.insert(id).second) << id << " used twice";
      if (i % 3 == 0) {
        ASSERT_GE(db.deleteRecords("data", "{}"), 1);
      }
    }
    mqtt.disconnect();
    reboot();  // nothing is saved on the way down, like a power loss
  }
}

TEST_P(CloudRowIdKinds, AnIdGivenByTheSketchIsIgnored) {
  createOnline(GetParam());
  ASSERT_TRUE(add("data", R"({"_ts":1000,"name":"a","_idx":77})"));
  JsonDocument batch;
  deserializeJson(batch, R"([{"_ts":2000,"name":"b","_idx":77},{"_ts":3000,"name":"c","_idx":"x"}])");
  ASSERT_EQ(db.addRecords("data", batch.as<JsonArray>()), 2);
  ASSERT_EQ(update("data", R"({"name":"b"})", R"({"name":"b1","_idx":1})"), 1);
  EXPECT_EQ(rows(), (Rows{{"a", 1}, {"b1", 2}, {"c", 3}}));
  EXPECT_TRUE(message(publishedCount() - 1)["doc"]["_idx"].isUnbound());
}

// Records from before the backup have no id: the first change numbers them
// all and goes out as a snapshot, every later one by id
TEST_P(CloudRowIdKinds, RecordsFromBeforeTheBackupAreNumberedByTheFirstChange) {
  create(GetParam());
  addNamed("a", 1000);
  addNamed("b", 2000);
  addNamed("c", 3000);
  EXPECT_EQ(rows(), (Rows{{"a", 0}, {"b", 0}, {"c", 0}})) << "no backup, no ids";
  ASSERT_TRUE(enableSync());
  ASSERT_TRUE(db.enableListSync("data"));
  online();
  ASSERT_EQ(db.deleteRecords("data", R"({"name":"b"})"), 1);
  ASSERT_EQ(types(), (std::vector<std::string>{"snapshot"}));
  const Rows numbered = rows();
  ASSERT_EQ(numbered.size(), 2u);
  EXPECT_GT(numbered[0].second, 0);
  EXPECT_GT(numbered[1].second, numbered[0].second);
  EXPECT_EQ(message(0)["docs"][1]["_idx"].as<long>(), numbered[1].second);
  clearPublished();
  ASSERT_EQ(db.deleteRecords("data", R"({"name":"c"})"), 1);
  ASSERT_EQ(types(), (std::vector<std::string>{"op"}));
  EXPECT_EQ(sel(0), "{\"_idx\":{\"$in\":[" + std::to_string(numbered[1].second) + "]}}");
  EXPECT_EQ(findNames("data", "{}"), (Names{"a"}));
}

TEST_P(CloudRowIdKinds, BackupSwitchedOffAndOnDoesNotRepeatIds) {
  createOnline(GetParam());
  addNamed("a", 1000);
  addNamed("b", 2000);
  ASSERT_TRUE(db.disableListSync("data"));
  addNamed("off", 2500);
  ASSERT_EQ(update("data", R"({"name":"a"})", R"({"name":"a1"})"), 1);
  EXPECT_EQ(rows(), (Rows{{"a1", 1}, {"b", 2}, {"off", 0}}));
  ASSERT_TRUE(db.enableListSync("data"));
  addNamed("c", 3000);
  EXPECT_EQ(rows().back().second, 3);
}

TEST_P(CloudRowIdKinds, RestoredRecordsKeepTheirIdsAndNewOnesFollow) {
  createOnline(GetParam());
  addNamed("old", 1);
  ASSERT_EQ(db.restoreFromCloud("data"), 1);
  ASSERT_TRUE(cloudSends(snapshotJson("data", "c1", 7, 0, true, R"([{"_ts":1000,"name":"a","_idx":500},{"_ts":2000,"name":"b","_idx":40}])")));
  EXPECT_EQ(rows(), (Rows{{"a", 500}, {"b", 40}}));
  clearPublished();
  addNamed("c", 3000);
  EXPECT_EQ(rows().back().second, 501);
  ASSERT_EQ(db.deleteRecords("data", R"({"name":"a"})"), 1);
  EXPECT_EQ(sel(1), R"({"_idx":{"$in":[500]}})");
}

// A copy made before ids existed: never answered with a data selector
TEST_P(CloudRowIdKinds, CopyWithoutIdsIsReplacedByASnapshotOnTheFirstChange) {
  createOnline(GetParam());
  ASSERT_EQ(db.restoreFromCloud("data"), 1);
  ASSERT_TRUE(cloudSends(snapshotJson("data", "c1", 7, 0, true, R"([{"_ts":1000,"name":"a"},{"_ts":2000,"name":"b","_idx":"bad"}])")));
  EXPECT_EQ(rows(), (Rows{{"a", 0}, {"b", 0}}));
  clearPublished();
  ASSERT_EQ(update("data", R"({"name":"a"})", R"({"name":"a1"})"), 1);
  EXPECT_EQ(types(), (std::vector<std::string>{"snapshot"}));
  EXPECT_GT(rows()[0].second, 0);
  EXPECT_GT(rows()[1].second, 0);
  EXPECT_EQ(state("data"), "insync");
}

// Changes made during a restore are replayed by what they selected, not by
// the ids of the records they replace, which belong to other records there
TEST_P(CloudRowIdKinds, ReplayAfterARestoreUsesTheOriginalSelector) {
  createOnline(GetParam());
  addNamed("a", 1000);
  addNamed("b", 2000);
  ASSERT_EQ(db.restoreFromCloud("data"), 1);
  ASSERT_EQ(db.deleteRecords("data", R"({"name":"a"})"), 1);  // id 1 here, 2 in the cloud's copy
  clearPublished();
  ASSERT_TRUE(cloudSends(snapshotJson("data", "c1", 7, 0, true, R"([{"_ts":1000,"name":"z","_idx":1},{"_ts":2000,"name":"a","_idx":2}])")));
  EXPECT_EQ(rows(), (Rows{{"z", 1}}));
  ASSERT_EQ(publishedCount(), 1u);
  EXPECT_EQ(sel(0), R"({"_idx":{"$in":[2]}})");
}

TEST_P(CloudRowIdKinds, ImportedRecordsAreNumberedAgain) {
  createOnline(GetParam());
  addNamed("a", 1000);
  if (GetParam() == Kind::Timestamp) return;  // importList() makes no timestamp list
  SPIFFS.writeRaw("/in.jsonl", "{\"name\":\"x\",\"_idx\":1}\r\n{\"name\":\"y\",\"_idx\":1}\r\n");
  ASSERT_TRUE(db.importList("data", "/in.jsonl", false));
  EXPECT_EQ(rows(), (Rows{{"x", 0}, {"y", 0}})) << "ids of another list mean nothing here";
  clearPublished();
  ASSERT_EQ(db.deleteRecords("data", R"({"name":"x"})"), 1);
  EXPECT_EQ(types(), (std::vector<std::string>{"snapshot"}));
  EXPECT_GT(rows()[0].second, 1);
}

TEST_F(CloudRowIdTest, MovedTimestampRecordKeepsItsIdAndAReplacementGetsANewOne) {
  createOnline(Kind::Timestamp);
  addNamed("a", 1000);
  addNamed("b", 2000);
  addNamed("c", 3000);
  clearPublished();
  ASSERT_EQ(update("data", R"({"name":"a"})", R"({"_ts":3000,"name":"a over c"})"), 1);
  EXPECT_EQ(sel(0), R"({"_idx":{"$in":[1]}})");
  EXPECT_EQ(rows(), (Rows{{"b", 2}, {"a over c", 1}}));
  addNamed("new b", 2000);
  EXPECT_EQ(rows(), (Rows{{"new b", 4}, {"a over c", 1}}));
}

// An entry logged by a version without ids is never sent as it is
TEST_F(CloudRowIdTest, OldOplogEntriesWithADataSelectorBecomeASnapshot) {
  createOnline(Kind::Json);
  addNamed("a", 1000);
  mqtt.disconnect();
  SPIFFS.writeRaw(oplogPath("data"), "{\"seq\":2,\"op\":\"delete\",\"sel\":{\"name\":\"b\"},\"n\":1}\r\n");
  reboot();
  ASSERT_EQ(connectAndSync(), 1);
  clearPublished();
  ASSERT_TRUE(cloudSends(statusJson("data", inst("data"), 1)));
  EXPECT_EQ(types(), (std::vector<std::string>{"snapshot"}));
}

// Records may be as long as the reader takes: an id must not push one over
TEST_F(CloudRowIdTest, RecordAtTheSizeLimitStaysReadable) {
  db.setMaxRecordSize(64);
  createOnline(Kind::Compact);
  for (int length = 30; length < 56; length++) {
    SCOPED_TRACE(length);
    ASSERT_EQ(db.deleteRecords("data", "{}"), length == 30 ? 0 : 1);
    ASSERT_TRUE(add("data", ("{\"n\":\"" + std::string(length, 'x') + "\"}").c_str()));
    ASSERT_EQ(db.getRecordCount("data"), 1);
  }
}

TEST(CloudOplogMessage, OnlyTheDataSelectorIsCutOff) {
  String out;
  const char* sel = R"("sel":{"_idx":{"$in":[1]}})";
  auto line = [&](const std::string& doc, const std::string& q) {
    return String(("{\"seq\":2,\"op\":\"update\"," + std::string(sel) + ",\"doc\":" + doc + ",\"n\":1" + q + "}").c_str());
  };
  const std::string tricky[] = {R"({"q":{"a":1},"n":2})", R"({"t":",\"q\":{\"x\":1}","u":"\\"})", R"({"l":[{"q":1},"}",{"q":2}]})"};
  for (auto& doc : tricky) {
    for (auto& q : tricky) {
      ASSERT_TRUE(DBOplog::messageOf(line(doc, ",\"q\":" + q), &out)) << doc << q;
      EXPECT_EQ(std::string(out.c_str()), std::string(line(doc, "").c_str()));
    }
    ASSERT_TRUE(DBOplog::messageOf(line(doc, ""), &out));
    EXPECT_EQ(std::string(out.c_str()), std::string(line(doc, "").c_str()));
  }
  EXPECT_FALSE(DBOplog::messageOf(R"({"seq":2,"op":"delete","sel":{"name":"a"},"n":1})", &out));
  EXPECT_FALSE(DBOplog::messageOf(R"({"seq":2,"op":"delete","n":1,"q":{"name":"a"}})", &out));
  EXPECT_FALSE(DBOplog::messageOf(R"({"seq":2,"op":"delete","sel":{"_idx")", &out));
}
