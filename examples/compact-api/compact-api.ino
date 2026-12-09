#include <QuarkDB.h>

// Compact lists: createList(name, true) stores the records of the list as
// MessagePack (ArduinoJson serializeMsgPack) behind a small header instead
// of JSON lines, which takes noticeably less flash. Compact is chosen list
// by list when the list is created; every other API call works the same on
// a compact list as on a JSON one. Lists created without the flag, and
// lists created by earlier versions of QuarkDB, stay in JSON form.
//
// Sizing (see API.md, "Prerequisites and design guidelines"): a compact
// list refuses to add a record whose MessagePack form is larger than
// setMaxRecordSize() (500 bytes by default), because that size is what
// QuarkDB reads records with. Keep it at what your records really need.

QuarkDB quarkDB;

void setup() {
  Serial.begin(115200);
  bool status = false;
  short timeout = 0;
  //Wait for max 30 secs init
  while(!status && (++timeout) < 3000) {
    status = quarkDB.init(QUARKDB_SPIFFS_FILE_TYPE);
    delay(10);
  }
  if(status) {
    Serial.println("QuarkDB initialized");
  }
  // Our sample records are well under 500 bytes, the default
  quarkDB.setMaxRecordSize(500);
}

void check(bool ok, const char* what) {
  Serial.printf("%s: %s\n", ok ? "OK   " : "ERROR", what);
}

void loop() {
  // Start clean: remove every list left from a previous run
  quarkDB.removeAllLists();

  // 1. Create a compact list. The only difference to the basic-api example
  //    is the second argument
  check(quarkDB.createList("compactList", true), "create compact list");
  // For comparison, the same data in a JSON list
  check(quarkDB.createList("jsonList"), "create JSON list");

  // 2. Add records: same JsonObject API, stored as MessagePack frames
  String nameArray[5]= {"test-0" , "test-1", "test-2", "test-3", "test-4"};
  int ageArray[5]= {30,43,46,24,36};
  float tempArray[5]= {23.4f , 24.8f, 25.8f, 26.1f, 25.9f};
  for(int i=0 ; i < 5; i++) {
    JsonDocument doc;
    doc["name"] = nameArray[i];
    doc["age"] = ageArray[i];
    doc["temp"] = tempArray[i];
    doc["tags"][0] = "sensor";
    doc["tags"][1] = i % 2 ? "odd" : "even";
    check(quarkDB.addRecord("compactList", doc.as<JsonObject>()), "add to compact list");
    check(quarkDB.addRecord("jsonList", doc.as<JsonObject>()), "add to JSON list");
  }
  check(quarkDB.getRecordCount("compactList") == 5, "count on compact list");

  // 3. Find: all filters and operators work the same
  JsonDocument results;
  int count = quarkDB.getRecords("compactList", "{\"age\" : { \"$gte\" : 36 } }", &results);
  check(count == 3, "find with $gte on compact list");
  serializeJson(results, Serial);
  Serial.println("");
  count = quarkDB.getRecords("compactList", "{\"tags\" : { \"$eleMatch\" : { \"$eq\" : \"odd\" } } }", &results);
  check(count == 2, "find with $eleMatch on compact list");

  // 4. Update and delete rewrite the list, keeping it compact
  JsonDocument updateDoc;
  updateDoc["name"] = "test-0";
  updateDoc["age"] = 31;
  check(quarkDB.updateRecords("compactList", "{\"age\" : 30 }", updateDoc.as<JsonObject>()) == 1, "update on compact list");
  check(quarkDB.deleteRecords("compactList", "{\"age\" : 31 }") == 1, "delete on compact list");
  check(quarkDB.getRecordCount("compactList") == 4, "count after delete");

  // 5. Compare the flash footprint of the two lists holding the same records
  File compactFile = SPIFFS.open("/__quarkdb__/compactList.jsonl", "r");
  File jsonFile = SPIFFS.open("/__quarkdb__/jsonList.jsonl", "r");
  if(compactFile && jsonFile) {
    Serial.printf("compact list: %u bytes, JSON list: %u bytes\n", (unsigned)compactFile.size(), (unsigned)jsonFile.size());
    compactFile.close();
    jsonFile.close();
  }

  // 6. The record size limit applies to compact lists
  String blob;
  for(int i = 0; i < 600; i++) blob += "x";
  JsonDocument bigDoc;
  bigDoc["blob"] = blob;
  check(!quarkDB.addRecord("compactList", bigDoc.as<JsonObject>()), "a 600 byte record is refused on a compact list");
  quarkDB.setMaxRecordSize(1000);
  check(quarkDB.addRecord("compactList", bigDoc.as<JsonObject>()), "accepted once the max record size is raised");
  quarkDB.setMaxRecordSize(500);

  // Serial monitor equivalents (see the commandline example):
  //   QUARKDB>db.create("compactList", true)
  //   QUARKDB>db.compactList.add({"name" : "test-0", "age" : 30})
  //   QUARKDB>show lists          -> compact lists are marked [compact]
  delay(10000);
}
