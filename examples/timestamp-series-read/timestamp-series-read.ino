#include <QuarkDB.h>

// Timestamp series list: READ operations.
//
// Records of a timestamp enabled list (createList(name, true)) are stored
// sorted by their root "_ts" key (epoch milliseconds), so every read returns
// them in timestamp order whatever the order they were added in, and a time
// range can be queried oldest or newest first.
//
// This sketch shows: ordered getRecords, filters, time range queries in both
// directions, exclusive bounds, row limits and the record count. The write
// operations are in the timestamp-series-write example, the command line in
// timestamp-series-commandline.
//
// The timestamps are fixed so the sketch runs without a network; keeping the
// clock right (NTP etc.) is up to the sketch. Use a 64-bit type (long long /
// int64_t) for timestamps: long is 32 bits on ESP8266/ESP32.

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

long long minuteTs(int minute) {
  return BASE_TIME + minute * MINUTE;
}

void printResults(const char* title, JsonDocument& results, int count) {
  Serial.printf("%s (%d matching)\n", title, count);
  for (JsonVariant reading : results.as<JsonArray>()) {
    long long ts = reading["_ts"].as<long long>();
    Serial.print("  _ts=" + reading["_ts"].as<String>());
    Serial.printf(" (minute %d) temp=%.1f %s\n", (int)((ts - BASE_TIME) / MINUTE), reading["temp"].as<float>(), reading["sensor"].as<const char*>());
  }
}

// Fills the list with readings of minutes 0..9 (minute 5 missing), added in
// a shuffled order to show that insertion order does not matter for reads
void seed() {
  quarkDB.createList("temps", true);
  int minutes[] = {7, 0, 9, 3, 1, 8, 4, 2, 6};
  for (int i = 0; i < 9; i++) {
    JsonDocument doc;
    doc["_ts"] = minuteTs(minutes[i]);
    doc["temp"] = 20.0f + minutes[i];
    doc["sensor"] = minutes[i] % 2 == 0 ? "s-even" : "s-odd";
    quarkDB.addRecord("temps", doc.as<JsonObject>());
  }
}

void loop() {
  seed();
  JsonDocument results;
  int count;

  // 1. Count
  Serial.printf("Record count: %d\n", quarkDB.getRecordCount("temps"));

  // 2. getRecords returns a timestamp list in ascending "_ts" order,
  //    whatever the order the readings were added in (7, 0, 9, 3, ...)
  count = quarkDB.getRecords("temps", "{}", &results);
  printResults("All readings, oldest first", results, count);

  // 3. Filters work as on any list; the order stays by "_ts"
  count = quarkDB.getRecords("temps", "{\"sensor\":\"s-even\"}", &results);
  printResults("Even sensor only", results, count);
  count = quarkDB.getRecords("temps", "{\"temp\":{\"$gte\":26}}", &results);
  printResults("temp >= 26", results, count);

  // 4. Row limit: the return value still counts every match
  count = quarkDB.getRecords("temps", "{}", &results, 3);
  printResults("First 3 of all", results, count);

  // 5. Time range, both bounds EXCLUSIVE: (minute 2, minute 6) gives 3 and 4
  //    (5 is missing). Ascending (true) = oldest first.
  count = quarkDB.getRecords("temps", "{}", minuteTs(2), minuteTs(6), true, &results);
  printResults("Strictly between minute 2 and 6, oldest first", results, count);
  //    To include minute 2 and 6 widen the bounds by 1 ms
  count = quarkDB.getRecords("temps", "{}", minuteTs(2) - 1, minuteTs(6) + 1, true, &results);
  printResults("Minutes 2 to 6 inclusive", results, count);

  // 6. Descending (false) = newest first, with a filter
  count = quarkDB.getRecords("temps", "{\"sensor\":\"s-odd\"}", minuteTs(0), minuteTs(9), false, &results);
  printResults("Odd sensor between minute 0 and 9, newest first", results, count);

  // 7. The newest N readings: the whole range, descending, with a limit.
  //    QUARKDB_TS_OPEN_START / QUARKDB_TS_OPEN_END lie outside every valid "_ts".
  count = quarkDB.getRecords("temps", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &results, 2);
  printResults("Two newest readings", results, count);

  // 8. Readings since a point in time (e.g. the last report), oldest first
  count = quarkDB.getRecords("temps", "{}", minuteTs(7), QUARKDB_TS_OPEN_END, true, &results);
  printResults("After minute 7", results, count);

  // 9. Empty ranges are fine: nothing strictly between 4 and 6 (5 is missing)
  count = quarkDB.getRecords("temps", "{}", minuteTs(4), minuteTs(6), true, &results);
  printResults("Strictly between minute 4 and 6", results, count);

  // 10. A range query needs a timestamp list
  quarkDB.createList("plain");
  count = quarkDB.getRecords("plain", "{}", 0, QUARKDB_TS_OPEN_END, true, &results);
  Serial.printf("Range query on a plain list returns %d (error)\n", count);
  quarkDB.deleteList("plain");

  quarkDB.deleteList("temps");
  delay(5000);
}
