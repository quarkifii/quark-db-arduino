#include <QuarkDB.h>

// Timestamp series list: WRITE operations.
//
// A timestamp enabled list (createList(name, true)) keeps every record sorted
// by its root "_ts" key, the reading time in epoch milliseconds, whatever the
// order the records arrive in. "_ts" is unique: adding a record with a "_ts"
// already stored replaces that record. A record must hold at least one field
// besides "_ts".
//
// This sketch shows: create, add (in and out of order), validation of "_ts",
// replacement, batch add, update with and without "_ts", delete (retention)
// and the max records limit. The read operations are in the
// timestamp-series-read example, the command line in
// timestamp-series-commandline.
//
// Keeping the clock right (NTP etc.) is up to the sketch: QuarkDB only
// compares the timestamps it is given. This example uses a fixed base time
// so it runs without a network. Use a 64-bit type (long long / int64_t) for
// timestamps: long is 32 bits on ESP8266/ESP32 and cannot hold milliseconds.

QuarkDB quarkDB;

// 2026-11-01 00:16:07 UTC as epoch milliseconds
const long long BASE_TIME = 1793640967000LL;
const long long MINUTE = 60000LL;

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
}

// Builds a reading {"_ts": BASE_TIME + minute minutes, "temp": temp, "sensor": "s1"}
void reading(JsonDocument& doc, int minute, float temp) {
  doc.clear();
  doc["_ts"] = BASE_TIME + minute * MINUTE;   // epoch milliseconds, integer
  doc["temp"] = temp;
  doc["sensor"] = "s1";
}

// Prints the minutes (relative to BASE_TIME) of the records as stored
void printStoredMinutes(const char* title) {
  JsonDocument results;
  quarkDB.getRecords("temps", "{}", &results);
  Serial.print(title);
  for (JsonVariant r : results.as<JsonArray>()) {
    Serial.printf(" %d", (int)((r["_ts"].as<long long>() - BASE_TIME) / MINUTE));
  }
  Serial.println();
}

void loop() {
  JsonDocument doc;

  // 1. Create a timestamp enabled list: second parameter true
  Serial.println("Creating timestamp list..");
  if(quarkDB.createList("temps", true)) {
    Serial.println("Successfully created list");
  }else {
    Serial.println("Failed to create list");
  }
  Serial.printf("isTimestampList: %s\n", quarkDB.isTimestampList("temps") ? "true" : "false");

  // 2. Add readings out of order. They are stored sorted by "_ts": minute 2
  //    arrives last but is stored between minutes 1 and 3.
  int minutes[] = {0, 1, 3, 4, 2};
  float temps[] = {21.0f, 21.5f, 22.5f, 23.0f, 22.0f};
  for(int i = 0; i < 5; i++) {
    reading(doc, minutes[i], temps[i]);
    if(quarkDB.addRecord("temps", doc.as<JsonObject>())) {
      Serial.printf("Added reading of minute %d\n", minutes[i]);
    }else {
      Serial.printf("ERROR: Failed to add reading of minute %d\n", minutes[i]);
    }
  }
  printStoredMinutes("Stored order:");   // 0 1 2 3 4

  // 3. "_ts" validation: missing, not an integer, or the only field
  doc.clear();
  doc["temp"] = 99.0f;
  Serial.printf("Without _ts rejected: %s\n", quarkDB.addRecord("temps", doc.as<JsonObject>()) ? "no" : "yes");
  doc.clear();
  doc["_ts"] = "1793640967000";                  // a string is not a timestamp
  doc["temp"] = 99.0f;
  Serial.printf("String _ts rejected: %s\n", quarkDB.addRecord("temps", doc.as<JsonObject>()) ? "no" : "yes");
  doc.clear();
  doc["_ts"] = BASE_TIME + 9 * MINUTE;           // nothing besides "_ts"
  Serial.printf("Empty record rejected: %s\n", quarkDB.addRecord("temps", doc.as<JsonObject>()) ? "no" : "yes");

  // 4. Same "_ts" replaces the stored reading (a corrected value); the count
  //    stays the same
  reading(doc, 4, 23.4f);
  quarkDB.addRecord("temps", doc.as<JsonObject>());
  Serial.printf("Record count after replacement (still 5): %d\n", quarkDB.getRecordCount("temps"));

  // 5. Several readings at once, best effort: the one without "_ts" is
  //    skipped, the others are stored in order with a single rewrite
  JsonDocument batch;
  JsonArray readings = batch.to<JsonArray>();
  JsonObject r1 = readings.add<JsonObject>();
  r1["_ts"] = BASE_TIME + 6 * MINUTE;
  r1["temp"] = 24.0f;
  r1["sensor"] = "s1";
  JsonObject r2 = readings.add<JsonObject>();
  r2["temp"] = 1.0f;                        // no "_ts": skipped
  JsonObject r3 = readings.add<JsonObject>();
  r3["_ts"] = BASE_TIME + 5 * MINUTE;
  r3["temp"] = 23.6f;
  r3["sensor"] = "s1";
  int stored = quarkDB.addRecords("temps", readings);
  Serial.printf("Batch: %d of 3 stored\n", stored);
  printStoredMinutes("Stored order:");   // 0 1 2 3 4 5 6

  // 6. Update without "_ts": every matched record keeps its own "_ts" and
  //    its other fields are replaced. Selectors are built with ArduinoJson
  //    so 64-bit timestamps are formatted safely on every core.
  JsonDocument selectorDoc;
  selectorDoc["_ts"] = BASE_TIME + 2 * MINUTE;
  String selector;
  serializeJson(selectorDoc, selector);                  // {"_ts":1793641087000}
  JsonDocument correction;
  correction["temp"] = 22.2f;
  correction["sensor"] = "s1";
  correction["corrected"] = true;
  int updated = quarkDB.updateRecords("temps", selector, correction.as<JsonObject>());
  Serial.printf("Corrected %d reading in place\n", updated);

  // 7. Update with "_ts": the selector must match exactly one record, which
  //    moves to that "_ts". Minute 6 becomes minute 7.
  selectorDoc.clear();
  selectorDoc["_ts"] = BASE_TIME + 6 * MINUTE;
  serializeJson(selectorDoc, selector);
  reading(doc, 7, 24.0f);
  updated = quarkDB.updateRecords("temps", selector, doc.as<JsonObject>());
  Serial.printf("Moved %d reading\n", updated);
  printStoredMinutes("Stored order:");   // 0 1 2 3 4 5 7
  //    ...but several matches cannot all take one "_ts": refused (-1)
  reading(doc, 8, 0.0f);
  updated = quarkDB.updateRecords("temps", "{}", doc.as<JsonObject>());
  Serial.printf("Update of every record onto one _ts refused: %s\n", updated == -1 ? "yes" : "no");
  //    ...and an update must not leave a record with nothing but its "_ts"
  JsonDocument noFields;
  updated = quarkDB.updateRecords("temps", selector, noFields.as<JsonObject>());
  Serial.printf("Empty update refused: %s\n", updated == -1 ? "yes" : "no");

  // 8. Max records: once the list holds that many, new records are refused
  //    while replacements still fit. Delete by "_ts" to make room.
  quarkDB.setMaxRecords(7);
  reading(doc, 9, 25.0f);
  Serial.printf("Add to a full list refused: %s\n", quarkDB.addRecord("temps", doc.as<JsonObject>()) ? "no" : "yes");
  reading(doc, 5, 23.7f);
  Serial.printf("Replacement on a full list stored: %s\n", quarkDB.addRecord("temps", doc.as<JsonObject>()) ? "yes" : "no");

  // 9. Retention: delete everything older than minute 3
  selectorDoc.clear();
  selectorDoc["_ts"]["$lt"] = BASE_TIME + 3 * MINUTE;
  serializeJson(selectorDoc, selector);                  // {"_ts":{"$lt":1793641147000}}
  int removed = quarkDB.deleteRecords("temps", selector);
  Serial.printf("Removed %d old readings, %d left\n", removed, quarkDB.getRecordCount("temps"));
  reading(doc, 9, 25.0f);
  Serial.printf("Add after making room: %s\n", quarkDB.addRecord("temps", doc.as<JsonObject>()) ? "stored" : "refused");
  printStoredMinutes("Stored order:");   // 3 4 5 7 9
  quarkDB.setMaxRecords(300);

  // 10. Clean up
  if(quarkDB.deleteList("temps")) {
    Serial.println("Deleted list");
  }
  delay(5000);
}
