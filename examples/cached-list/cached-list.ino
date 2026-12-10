#include <QuarkDB.h>

// Cached lists
//
// A cached list keeps its records in memory, so getRecords()/getRecordCount()
// never touch the file system. Writes still go to the SPIFFS file first and
// the memory copy is kept in step, so nothing is lost on a reset.
//
// The memory an ESP8266/ESP32 can spare is small, so the cache is bounded:
//  - setMaxCachedList(n)        : lists held in memory at the same time
//  - setMaxCacheRecordsSize(b)  : record bytes held in memory, all lists together
// Both are clamped to a system limit, and a list is only held in memory while
// enough free heap remains for the sketch. A list that does not fit is never
// an error: it is simply served from the file until it fits again.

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
  // Limits for this sketch: one list in memory, at most 1024 bytes of records.
  // Defaults are 2 lists and 4096 bytes.
  quarkDB.setMaxCachedList(1);
  quarkDB.setMaxCacheRecordsSize(1024);
}

// getCacheStatus() reports the limits, what is in memory and the state of
// every list used since the reset (the same text as "show cache" in the CLI)
void printCacheState(const char* when) {
  Serial.printf("[%s] sensors enabled: %s, in memory: %s\n", when,
                quarkDB.isCachedListEnabled("sensors") ? "yes" : "no",
                quarkDB.isListCached("sensors") ? "yes" : "no");
  Serial.println(quarkDB.getCacheStatus());
}

void loop() {
  // 1. Create the list and enable its cache (after createList()). The setting
  //    is persisted on SPIFFS: after a reset the list is loaded again by its
  //    first read/write, and calling enableCachedList() again is harmless.
  //    Only the limits set in setup() have to be set again.
  Serial.println("Creating list..");
  quarkDB.createList("sensors");
  if(quarkDB.enableCachedList("sensors")) {
    Serial.println("Cache enabled for sensors");
  }else {
    Serial.println("ERROR: could not enable cache (list missing?)");
  }
  printCacheState("after enable");

  // 2. Writes go to the file and to the memory copy
  for(int i = 0; i < 10; i++) {
    JsonDocument doc;
    doc["id"] = i;
    doc["room"] = (i % 2 == 0) ? "kitchen" : "bedroom";
    doc["temp"] = 20.0 + i;
    quarkDB.addRecord("sensors", doc.as<JsonObject>());
  }
  printCacheState("after 10 records");

  // 3. Reads are answered from memory: the filter is applied to the records
  //    held as JSON objects, nothing is read from flash or parsed.
  JsonDocument results;
  unsigned long started = micros();
  int count = quarkDB.getRecords("sensors", "{\"room\" : \"kitchen\"}", &results);
  unsigned long took = micros() - started;
  Serial.printf("%d kitchen sensors found in %lu us: ", count, took);
  serializeJson(results, Serial);
  Serial.println("");
  Serial.printf("Total records: %d\n", quarkDB.getRecordCount("sensors"));

  // 4. Crossing the size limit is not an error. The record is on file, but
  //    the list turns into a file stored list until it fits again.
  for(int i = 10; i < 40; i++) {
    JsonDocument doc;
    doc["id"] = i;
    doc["room"] = "garage";
    doc["temp"] = 10.0 + i;
    if(!quarkDB.addRecord("sensors", doc.as<JsonObject>())) {
      Serial.printf("ERROR: add failed for %d\n", i);
    }
  }
  printCacheState("after 40 records (over the 1024 byte limit)");
  Serial.printf("Total records (read from file): %d\n", quarkDB.getRecordCount("sensors"));

  // 5. Once it fits again, the next read/write caches it again
  int deleted = quarkDB.deleteRecords("sensors", "{\"room\" : \"garage\"}");
  Serial.printf("Deleted %d garage sensors\n", deleted);
  Serial.printf("Total records: %d\n", quarkDB.getRecordCount("sensors"));
  printCacheState("after delete and read");

  // 6. Disabling keeps the list on file only until enabled again
  quarkDB.disableCachedList("sensors");
  printCacheState("after disable");
  Serial.printf("Total records (read from file): %d\n", quarkDB.getRecordCount("sensors"));

  Serial.println("Deleting list now");
  quarkDB.deleteList("sensors");
  delay(5000);
}
