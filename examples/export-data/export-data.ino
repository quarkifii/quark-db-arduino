#include <QuarkDB.h>

// Exporting data out of QuarkDB:
//  - exportList(list, file, isCompact): one list to a file, either as JSON
//    lines (usable with any other tool) or in QuarkDB's compact form
//  - exportAll(file): every list, with its records and format, into one
//    archive file that importAll() can restore
//
// Exports stream the records one at a time, so a list can be far larger
// than the free heap; they are not limited by memory. The target file is
// overwritten, and removed again if the export fails part way. A file name
// may be given with or without a leading "/", must be at most 31 characters
// and must not be inside /__quarkdb__/. See API.md, "Prerequisites and
// design guidelines", for the list limit an archive respects.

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
}

void check(bool ok, const char* what) {
  Serial.printf("%s: %s\n", ok ? "OK   " : "ERROR", what);
}

void addSamples(const char* listName) {
  String nameArray[5]= {"test-0" , "test-1", "test-2", "test-3", "test-4"};
  int ageArray[5]= {30,43,46,24,36};
  for(int i=0 ; i < 5; i++) {
    JsonDocument doc;
    doc["name"] = nameArray[i];
    doc["age"] = ageArray[i];
    check(quarkDB.addRecord(listName, doc.as<JsonObject>()), "add record");
  }
}

void printFileSize(const char* path) {
  File file = SPIFFS.open(path, "r");
  if(file) {
    Serial.printf("%s: %u bytes\n", path, (unsigned)file.size());
    file.close();
  }
}

void loop() {
  // Some data to export: a JSON list and a compact list
  quarkDB.removeAllLists();
  check(quarkDB.createList("sensors"), "create JSON list");
  check(quarkDB.createList("events", true), "create compact list");
  addSamples("sensors");
  addSamples("events");

  // 1. One list as JSON lines: one JSON document per line, from either kind of list
  check(quarkDB.exportList("sensors", "/sensors.jsonl", false), "export JSON list as JSON lines");
  check(quarkDB.exportList("events", "/events.jsonl", false), "export compact list as JSON lines");
  printFileSize("/sensors.jsonl");

  // 2. One list in the compact form: smaller, and importList(.., true) reads it back
  check(quarkDB.exportList("sensors", "/sensors.qdb", true), "export JSON list as compact file");
  check(quarkDB.exportList("events", "/events.qdb", true), "export compact list as compact file");
  printFileSize("/sensors.qdb");

  // 3. Every list into one archive, a backup of the whole database
  check(quarkDB.exportAll("/quarkdb-export.dm"), "export all lists");
  printFileSize("/quarkdb-export.dm");

  // 4. Failures leave no partial file behind
  check(!quarkDB.exportList("missing", "/missing.jsonl", false), "exporting a missing list fails");
  check(!quarkDB.exportList("sensors", "/__quarkdb__/copy.jsonl", false), "exporting into the DB folder is refused");
  check(!SPIFFS.exists("/missing.jsonl"), "no file left behind");

  // Serial monitor equivalents (see the commandline example):
  //   QUARKDB>db.exportList("sensors", "sensors.jsonl", false)
  //   QUARKDB>db.exportList("sensors", "sensors.qdb", true)
  //   QUARKDB>db.exportAll("quarkdb-export.dm")
  delay(10000);
}
