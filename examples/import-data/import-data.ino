#include <QuarkDB.h>

// Importing data into QuarkDB:
//  - importList(list, file, isCompact): replaces (or creates) one list from
//    a file of JSON lines (isCompact = false) or a compact file (true). The
//    list takes the form of the file, so export + import also converts a
//    list between JSON and compact.
//  - importAll(file): restores every list from an archive written by
//    exportAll(): lists in the archive are recreated in their original form,
//    lists with the same name are replaced, all other lists are removed.
//
// Both imports are cautious: the input is loaded and validated completely
// into temporary files first, and the existing lists are only replaced once
// everything checked out. A bad file, a full flash or a power loss leaves
// the DB as it was.
//
// Memory (see API.md, "Prerequisites and design guidelines"): the imports
// are the only operations that load data into memory. importList loads the
// whole file; importAll loads one list's section of the archive at a time.
// Each checks the free heap for the block, one parsed record and an 8 KB
// headroom before allocating; if that fails the import returns false with
// "ERROR:Not enough memory to load ->..." and nothing is changed. Keep
// individual lists small enough to load on your board, and
// setMaxRecordSize() at the size your records really need.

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
  // The DB of this example never holds more than a handful of lists
  quarkDB.setMaxListCount(10);
  Serial.printf("Free heap before imports: %u bytes\n", ESP.getFreeHeap());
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

// Writes a small JSON lines file by hand, as another tool might
void writeInputFile() {
  File file = SPIFFS.open("/inputfile.jsonl", "w");
  if(file) {
    file.println("{\"name\":\"from-file-1\",\"age\":50}");
    file.println("{\"name\":\"from-file-2\",\"age\":51}");
    file.close();
  }
}

void loop() {
  // Files to import from: one written by hand, the others exported
  quarkDB.removeAllLists();
  writeInputFile();
  check(quarkDB.createList("sensors"), "create a list");
  addSamples("sensors");
  check(quarkDB.exportList("sensors", "/sensors.qdb", true), "export it as a compact file");
  check(quarkDB.createList("events", true), "create a compact list");
  addSamples("events");
  check(quarkDB.exportAll("/quarkdb-export.dm"), "back up the whole database");

  // 1. Import a JSON lines file into a new list
  check(quarkDB.importList("imported", "/inputfile.jsonl", false), "import JSON lines into a new list");
  check(quarkDB.getRecordCount("imported") == 2, "imported record count");

  // 2. Import a compact file: the list becomes compact (this converts "sensors")
  check(quarkDB.importList("sensors", "/sensors.qdb", true), "replace sensors from its compact export");
  check(quarkDB.getRecordCount("sensors") == 5, "sensors still has its 5 records, now stored compact");

  // 3. importList replaces a list only after the whole file was validated
  check(!quarkDB.importList("sensors", "/does-not-exist.jsonl", false), "import of a missing file fails");
  check(quarkDB.getRecordCount("sensors") == 5, "sensors unchanged after the failed import");

  // 4. Restore the whole database from the archive: lists not in it are removed
  check(quarkDB.deleteList("events"), "delete a list");
  check(quarkDB.importAll("/quarkdb-export.dm"), "import all lists");
  check(quarkDB.getRecordCount("events") == 5, "deleted list is back");
  check(quarkDB.getRecordCount("imported") == -1, "list that was not in the backup is gone");

  // Serial monitor equivalents (see the commandline example):
  //   QUARKDB>db.importList("imported", "inputfile.jsonl", false)
  //   QUARKDB>db.importList("sensors", "sensors.qdb", true)
  //   QUARKDB>db.importAll("quarkdb-export.dm")
  delay(10000);
}
