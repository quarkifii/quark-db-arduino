#include <QuarkDB.h>

QuarkDB quarkDB;

void setup() {
  // put your setup code here, to run once:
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
// This will allow command line interface commands to be processed and executed..
// Open Serial Monitor and execute these commands to have a command line interface with the db
// Send the serial commands terminated with crlf(newline)
// See examples below
void loop() {
  quarkDB.processSerialCommand();
}
//examples
// command to show all lists (compact lists are marked with [compact])
//QUARKDB>show lists
// command to create list
//QUARKDB>db.create("testMyList")
// command to create a compact list (records stored as MessagePack instead of JSON lines)
//QUARKDB>db.create("compactList", true)
// command to add simple objects to lists
// use db.<listName>.command
//QUARKDB>db.testMyList.add({"t1" : 21.4})
//QUARKDB>db.testMyList.add({"t1" : 21.4 , "t3" : 32.2})
//QUARKDB>db.testMyList.add({"t1" : 23.3 , "t2" : 89.7})
// command to add complex objects to lists
//QUARKDB>db.testMyList.add({"t1" : {"inner" : [2,4,3,2]}  , "t2" : 44 , "t3" : 54.32})
//QUARKDB>db.testMyList.add({"t1" : {"inner" : [6,8,9,3]}  , "t2" : 66})
// command to do total count
//QUARKDB>db.testMyList.count()
// command to do simple query.
//QUARKDB>db.testMyList.find({"t1" : 21.4})
// command to do simple query.
//QUARKDB>db.testMyList.find({"t1" : 21.4 , "t3" : 32.2})
// command to do query with greater than or equal operand $gte
//QUARKDB>db.testMyList.find({"t1" : { "$gte" : 21 } })
// command to do query with less than or equal operand $lte
//QUARKDB>db.testMyList.find({"t1" : { "$lte" : 24 } })
// command to do query with array element match
//QUARKDB>db.testMyList.find({"t1.inner" : { "$eleMatch" : {"$eq" : 6} } })
//QUARKDB>db.testMyList.find({"t1.inner" : { "$eleMatch" : {"$lte" : 3} } })
// command to do update with matching filter
//QUARKDB>db.testMyList.update({ "filter" : {"t1" : 23.3} , "updateObj" : {"t1" : 23.3 , "t2" : 99.7} })
// command to do query with a nested element or an array index (json path)
// paths are object members and array indexes only: "a.b.c", "a[0].b[5].c", "a.0.b"
//QUARKDB>db.testMyList.find({"t1.inner[0]" : 6})
//QUARKDB>db.testMyList.find({"t1.inner.1" : {"$gte" : 4}})
//
// ---- aggregate functions ----
// Chain .aggregate("TYPE" , "element") after find(...) to aggregate one element
// of the matching records. TYPE is MAX, MIN, SUM, AVG or COUNT (any case).
// Only the value is printed, rounded to two decimals: "21.40", "4.43", and
// without decimals when they would be ".00": "4" rather than "4.00".
// command to get the largest t1 of all records
//QUARKDB>db.testMyList.find({}).aggregate("MAX" , "t1")
// command to get the smallest t1 of the records having t2
//QUARKDB>db.testMyList.find({"t2" : {"$gte" : 0}}).aggregate("MIN" , "t1")
// command to sum and average t2
//QUARKDB>db.testMyList.find({}).aggregate("SUM" , "t2")
//QUARKDB>db.testMyList.find({}).aggregate("AVG" , "t2")
// command to count the records having t3 (COUNT counts any value, even strings)
//QUARKDB>db.testMyList.find({}).aggregate("COUNT" , "t3")
// command to aggregate an element inside an object or an array (json path)
//QUARKDB>db.testMyList.find({}).aggregate("SUM" , "t1.inner[0]")
//QUARKDB>db.testMyList.find({}).aggregate("MAX" , "t1.inner.3")
// Constraints
//  * records where the element is missing (or null) are skipped
//  * MAX, MIN, SUM and AVG skip elements that are not numbers; COUNT takes any
//  * SUM and COUNT of nothing print 0; MAX, MIN and AVG of nothing print
//    "No matching record with numeric element ->t1"
//  * the element path may be at most 64 characters; longer prints
//    "ERROR:Aggregate element longer than 64 characters"
//  * every matching record is read (the max_records setting only limits find)
//  * the heap is checked before each record is parsed: on a board low on
//    memory the command stops with "ERROR: Not enough free memory to read a
//    record of N bytes" instead of rebooting; free memory and run it again
//
// ---- aggregate functions grouped by an element ----
// Chain .groupBy("element") after .aggregate(...) to get the aggregate for each
// distinct value of a second element, printed as [{"value" : aggregate , ...}]
// in first seen order, e.g. [{"21.4" : 2 , "23.3" : 1}]
// command to count records per t1 value
//QUARKDB>db.testMyList.find({}).aggregate("COUNT" , "t1").groupBy("t1")
// command to get the largest t3 per t2 among the records having t1 >= 21
//QUARKDB>db.testMyList.find({"t1" : {"$gte" : 21}}).aggregate("MAX" , "t3").groupBy("t2")
// command to group by an element inside an array
//QUARKDB>db.testMyList.find({}).aggregate("AVG" , "t2").groupBy("t1.inner[0]")
// Constraints (in addition to the ones above)
//  * the group by element must be a string, number or boolean; records where it
//    is missing, an object or an array are skipped. Numbers and booleans become
//    keys as their json text: "44", "true"
//  * the group by path may be at most 64 characters; longer prints
//    "ERROR:Group by element longer than 64 characters"
//  * each group costs a little heap; the heap is checked before creating one
//    and the command stops with "ERROR: Not enough free memory for more
//    aggregate groups (N so far)" when it would run the board out of memory.
//    Narrow the find(...) selector or group by an element with fewer values
//  * only .groupBy(..) may follow .aggregate(..), and nothing may follow
//    .groupBy(..); the output is a single object inside an array, [{...}]
//
// command to do delete with matching filter
//QUARKDB>db.testMyList.delete({"t1" : 23.3})
// command to do delete list
//QUARKDB>db.delete("testMyList")
// commands to change the limits (see API.md, "Prerequisites and design guidelines")
//QUARKDB>set max_record_size=600
//QUARKDB>set max_records=600
//QUARKDB>set max_list_count=20
// command to export a list to a file, as JSON lines (false) or compact (true)
//QUARKDB>db.exportList("testMyList", "outfile.jsonl", false)
//QUARKDB>db.exportList("testMyList", "outfile.qdb", true)
// command to import a file as a list, replacing a list of the same name.
// The list takes the form of the file: JSON lines (false) or compact (true)
//QUARKDB>db.importList("testMyList", "inputfile.jsonl", false)
//QUARKDB>db.importList("testMyList", "inputfile.qdb", true)
// command to export all lists to one file
//QUARKDB>db.exportAll("quarkdb-export.dm")
// command to restore all lists from that file (existing lists are removed first)
//QUARKDB>db.importAll("quarkdb-export.dm")
//
// Timestamp series lists (db.createTimedList("temps"), find({}).range(...))
// are shown in the timestamp-series-commandline example
//
// cached lists: keep the records of a list in memory so finds and counts do not read the file.
// command to set the limits of the cache (clamped to the system limits, defaults 2 lists / 4096 bytes)
//QUARKDB>db.setMaxCachedList(2)
//QUARKDB>db.setMaxCacheRecordsSize(2048)
// command to enable the cache of a list (after db.create). The setting survives a reset.
// A list that does not fit in the limits stays enabled and is served from the file until it fits
//QUARKDB>db.enableCache("testMyList")
// finds and counts answered from memory are tagged with [cached]
//QUARKDB>db.testMyList.count()
//QUARKDB>db.testMyList.find({"t1" : 21.4})
// command to show which lists are cached and how much memory they use
//QUARKDB>show cache
// command to disable the cache of a list (it stays on file only until enabled again)
//QUARKDB>db.disableCache("testMyList")
