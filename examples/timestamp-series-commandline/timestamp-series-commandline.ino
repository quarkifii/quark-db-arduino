#include <QuarkDB.h>

// Timestamp series list: COMMAND LINE.
//
// Open the Serial Monitor (115200 baud, newline line ending) and type the
// commands listed below at the QUARKDB> prompt. The API versions of the same
// operations are in the timestamp-series-write and timestamp-series-read
// examples.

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

void loop() {
  quarkDB.processSerialCommand();
}

// ---- create ---------------------------------------------------------------
// createTimedList creates a timestamp enabled list
//QUARKDB>db.createTimedList("temps")
// show lists marks timestamp lists with [timestamp]
//QUARKDB>show lists

// ---- add ------------------------------------------------------------------
// Every record needs "_ts" (epoch milliseconds, integer) and at least one
// other field. Records are stored sorted by "_ts" whatever the order given:
// here minute 2 (..087000) is added before minute 1 (..027000).
//QUARKDB>db.temps.add({"_ts" : 1793640967000 , "temp" : 21.0 , "sensor" : "s1"})
//QUARKDB>db.temps.add({"_ts" : 1793641087000 , "temp" : 22.0 , "sensor" : "s1"})
//QUARKDB>db.temps.add({"_ts" : 1793641027000 , "temp" : 21.5 , "sensor" : "s1"})
// find returns them in "_ts" order: minutes 0, 1, 2
//QUARKDB>db.temps.find({})
// Rejected: no "_ts", "_ts" not an integer, nothing besides "_ts"
//QUARKDB>db.temps.add({"temp" : 99})
//QUARKDB>db.temps.add({"_ts" : "1793641147000" , "temp" : 99})
//QUARKDB>db.temps.add({"_ts" : 1793641147000})
// Same "_ts" replaces the stored record (count stays 3)
//QUARKDB>db.temps.add({"_ts" : 1793641087000 , "temp" : 22.2 , "sensor" : "s1"})
//QUARKDB>db.temps.count()
// Several at once, best effort: the element without "_ts" is skipped
//QUARKDB>db.temps.add([{"_ts" : 1793641207000 , "temp" : 23.0}, {"temp" : 1}, {"_ts" : 1793641147000 , "temp" : 22.5}])

// ---- read -----------------------------------------------------------------
// Filters work as on any list, results stay in "_ts" order
//QUARKDB>db.temps.find({"temp" : {"$gte" : 22}})
// Time range: startTimeInMs, endTimeInMs (both EXCLUSIVE) and the order,
// -1 newest first or 1 oldest first (1 when omitted)
//QUARKDB>db.temps.find({}).range(1793640967000, 1793641207000, -1)
//QUARKDB>db.temps.find({}).range(1793640967000, 1793641207000, 1)
//QUARKDB>db.temps.find({"sensor" : "s1"}).range(1793640966999, 1793641207001)
// The newest readings: the whole range descending, capped by max_records
//QUARKDB>set max_records=2
//QUARKDB>db.temps.find({}).range(-1, 9007199254740992, -1)
//QUARKDB>set max_records=300

// ---- update ---------------------------------------------------------------
// Without "_ts" in updateObj: matched records keep their "_ts", the other
// fields are replaced (any number of matches)
//QUARKDB>db.temps.update({ "filter" : {"_ts" : 1793641027000} , "updateObj" : {"temp" : 21.7 , "sensor" : "s1" , "corrected" : true} })
//QUARKDB>db.temps.update({ "filter" : {"sensor" : "s1"} , "updateObj" : {"sensor" : "s2"} })
// With "_ts": the selector must match exactly one record, which moves to it
//QUARKDB>db.temps.update({ "filter" : {"_ts" : 1793641207000} , "updateObj" : {"_ts" : 1793641267000 , "temp" : 23.0} })
// Refused: several matches cannot share one "_ts"
//QUARKDB>db.temps.update({ "filter" : {} , "updateObj" : {"_ts" : 1793641327000 , "temp" : 0} })
// Refused: an update must not leave a record with nothing but its "_ts"
//QUARKDB>db.temps.update({ "filter" : {"_ts" : 1793641027000} , "updateObj" : {} })
//QUARKDB>db.temps.update({ "filter" : {"_ts" : 1793641027000} , "updateObj" : {"_ts" : 1793641027000} })

// ---- delete ---------------------------------------------------------------
// Retention: delete readings older than a timestamp
//QUARKDB>db.temps.delete({"_ts" : {"$lt" : 1793641087000}})
//QUARKDB>db.temps.count()
//QUARKDB>db.delete("temps")
