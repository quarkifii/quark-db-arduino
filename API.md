


# QuarkDB API and Command Line Details

## Include Library

```arduino 
#include  <QuarkDB.h> 
```   
## Setup
Make sure Arduino IDE is setup with ESP8266/ESP32 development configurations
### Begin

Initialize the library with the specified file type (QUARKDB_SPIFFS_FILE_TYPE is supported now) .

```arduino 
bool status = quarkDB.init(QUARKDB_SPIFFS_FILE_TYPE);  
if(status)  {  
 Serial.println("QuarkDB initialized");  
} 
``` 
Returns `true` on success, `false` on failure.


### Set Command Line Interface to process CLI Commands

Initialize the Serial Interface
```arduino 
Serial.begin(115200);  
```  
Add the below line in loop() function.

```arduino 
void  loop()  {  
 quarkDB.processSerialCommand();
}  
```
* This will process serial commands sent using serial monitor

## DB Operations
By default QuarkDB assumes each json record of 500 bytes maximum.  
By default QuarkDB assumes maximum 300 records in a list.  
Above defaults can be modified by relevant APIs as defined below

### Create a DB List
#### Using API
List name must be below 12 characters
```arduino
bool cStatus = quarkDB.createList("testMyList");  
if(cStatus)  {  
  Serial.println("Successfully added List");  
}else  {  
 Serial.println("Failed To add");  
} 
```
A second, optional boolean creates a [timestamp series list](#timestamp-series-lists) (default `false`):
```arduino
bool cStatus = quarkDB.createList("testMyList", true);
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.create("testMyList")
out# Successfully created ->testMyList  

cmd# QUARKDB>db.create("testMyList", true)
out# Successfully created ->testMyList (timestamp)
``` 
### Add Element to a DB List
#### Using API
```arduino 
JsonDocument doc;  
doc["age"] = 23;  
doc["name"] = "John";  
bool statusA = quarkDB.addRecord("testMyList", doc.as<JsonObject>());  
if(statusA) {  
  Serial.printf("Successfully added \n");
 }else {  
  Serial.printf("ERROR:Failed To add \n ");
}  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.add({"age" : 23 , "name" : "John"}) 
out# writing record {"age":23,"name":"John"}
Successfully added to ->testMyList 
``` 
### Add Several Elements at once (best effort)
#### Using API
Every object of the array is stored as far as the max records setting allows; elements that are not objects (or, on a timestamp list, lack a valid `_ts`) are skipped.
Returns the number of records stored, `-1` if the list does not exist.
```arduino 
JsonDocument batch;
deserializeJson(batch, "[{\"age\":23,\"name\":\"John\"},{\"age\":31,\"name\":\"Jane\"}]");
int stored = quarkDB.addRecords("testMyList", batch.as<JsonArray>());
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.add([{"age" : 23 , "name" : "John"}, {"age" : 31 , "name" : "Jane"}]) 
out# writing record {"age":23,"name":"John"}
writing record {"age":31,"name":"Jane"}
Successfully added 2/2 to ->testMyList
``` 
### Get Total Record Count of a DB List
#### Using API
```arduino 
int totalCount = quarkDB.getRecordCount("testMyList");  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.count()  
out# Total Count -> 1 [max records set : 300, max single record size set : 500 ]
```  
### Comparison Operators Supported for Data Retrieval
```
$eq - Equality  
$gt - Greater Than  
$lt - Lesser Than  
$gte - Greter than or equal to  
$lte - Less than or equal to  
$eleMatch - Matching with array element  
```  
### Get Records from a DB List with empty filter
#### Using API
Results are returned in a reference of JsonDocument passed
```arduino 
JsonDocument results;  
//Get All records with empty filter  
int count = quarkDB.getRecords("testMyList" , "{}" , &results);  
serializeJson(results, Serial);  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.find({})  
out# [

  {

    "age": 23,

    "name": "John"

  }

]

1/1 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
```  
### Get Records from a DB List with basic equality filter
#### Using API
Results are returned in a reference of JsonDocument passed
```arduino 
JsonDocument results;  
//Get All records with records having age equal to 33  
int count = quarkDB.getRecords("testMyList" , "{\"age\" : 23 }" , &results);  
serializeJson(results, Serial);  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.find({"age" : 23})  
out# [

  {

    "age": 23,

    "name": "John"

  }

]

1/1 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
```  
### Get Records from a DB List with basic greater than filter
#### Using API
Results are returned in a reference of JsonDocument passed
```arduino 
JsonDocument results;  
//Get All records with records having age equal to 33  
int count = quarkDB.getRecords("testMyList" , "{\"age\" : { \"$gt\" : 22 } }" , &results);  
serializeJson(results, Serial);  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.find({"age" : {"$gt" : 22 }})  
out# [

  {

    "age": 23,

    "name": "John"

  }

]

1/1 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
```  
### Get Records from a DB List with basic greater than or equal filter
#### Using API
Results are returned in a reference of JsonDocument passed
```arduino 
JsonDocument results;  
//Get All records with records having age equal to 33  
int count = quarkDB.getRecords("testMyList" , "{\"age\" : { \"$gte\" : 22 } }" , &results);  
serializeJson(results, Serial);  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.find({"age" : {"$gte" : 22 }})  
out# [

  {

    "age": 23,

    "name": "John"

  }

]

1/1 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
```  
### Get Records from a DB List with basic less than filter
#### Using API
Results are returned in a reference of JsonDocument passed
```arduino 
JsonDocument results;  
//Get All records with records having age equal to 33  
int count = quarkDB.getRecords("testMyList" , "{\"age\" : { \"$lt\" : 25 } }" , &results);  
serializeJson(results, Serial);  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.find({"age" : {"$lt" : 25 }})  
out# [

  {

    "age": 23,

    "name": "John"

  }

]

1/1 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
```  
### Get Records from a DB List with basic less than or equal filter
#### Using API
Results are returned in a reference of JsonDocument passed
```arduino 
JsonDocument results;  
//Get All records with records having age equal to 33  
int count = quarkDB.getRecords("testMyList" , "{\"age\" : { \"$lte\" : 25 } }" , &results);  
serializeJson(results, Serial);  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.find({"age" : {"$lte" : 25 }})  
ou# [

  {

    "age": 23,

    "name": "John"

  }

]

1/1 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
```  
### Get Records from a DB List with matching element within an array
Suppose elements are as follows  
[  
{ innerArray : [1,2,3,4] , id : "test1"},  
{ innerArray : [5,6,7,8] , id : "test2"},  
]

#### Using API
Results are returned in a reference of JsonDocument passed
```arduino 
JsonDocument results;  
//Get All records with records having inner array one element equal to 2  
int count = quarkDB.getRecords("testMyList" , "{\"innerArray\"  : { \"$eleMatch\": { \"$eq\" : 2 } } }" , &results);  
serializeJson(results, Serial);  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.find({"innerArray" : { "$eleMatch" : {"$eq" : 2 }}})  
out# [

  {

    "innerArray": [

      1,

      2,

      3,

      4

    ],

    "id": "test1"

  }

]

1/1 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
```  
### Update Record
#### Using API
Pass the filter to match records and the new updated object to replace matched records. Partial update is not supported now
```arduino 
JsonDocument updateDoc;  
updateDoc["name"] = "Alter";  
updateDoc["age"] = 43;  
//pass the list name, matching selector and the new object to replace for all matched records  
int updateCount = quarkDB.updateRecords("testMyList", "{\"age\" : 23 }" , updateDoc.as<JsonObject>());  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.update({ "filter" : {"age" : 23} , "updateObj" : {"age" : 43 , "name" : "Alter"} })
out#  updating object1

Results Updated Count [1]  
```  
### Delete Record
#### Using API
Pass the filter to match records and delete
```arduino 
int deleteCount = quarkDB.deleteRecords("testMyList", "{\"age\" : 43 }"  );  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.delete({"age" : 43})  
out# Results Deleted Count [1]
```  
### Delete List
#### Using API
Pass the list name to delete
```arduino 
bool dStatus = quarkDB.deleteList("testMyList");  
if(dStatus)  {  
  Serial.println("Successfully deleted List");
 }else{  
 Serial.println("Failed To delete");
 }  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.delete("testMyList")  
out# Successfully deleted ->testMyList
```  
## Timestamp Series Lists
A timestamp enabled list is made for IoT time series data (sensor readings, events). It differs from a plain list in these ways:

* Every record must carry the root level key **`_ts`**: the timestamp in **epoch milliseconds** as an integer from `0` to `9007199254740991` (2^53 - 1).
  Floats (`1793640967000.5`), strings (`"1793640967000"`), booleans, null, negative and missing values are rejected and the record is not stored.
* A record must hold **at least one field besides `_ts`**: `{"_ts": 1793640967000}` carries no data and is rejected, on add and on update alike.
* Records are stored **sorted by `_ts`** in one contiguous file, whatever the order they are added in. `find`/`getRecords` return them in timestamp order (ascending) instead of insertion order.
* **`_ts` is unique.** Adding a record whose `_ts` already exists replaces the stored record.
* Time range queries with ascending or descending order are available (`getRecords(..., startTime, endTime, ascending, ...)` / `find({}).range(...)`).

QuarkDB only compares and orders the timestamps you pass in; keeping the clock right (NTP etc.) is up to the sketch.
`_ts` values are passed as `long long` in the API (`long` is only 32 bits on ESP8266/ESP32 and cannot hold epoch milliseconds).

### Create a Timestamp List
#### Using API
```arduino
bool cStatus = quarkDB.createList("temps", true);
// later
bool isSeries = quarkDB.isTimestampList("temps");   // true only if the list exists and is timestamp enabled
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.create("temps", true)
out# Successfully created ->temps (timestamp)

cmd# QUARKDB>show lists
out# Lists found are..
temps (timestamp)
``` 
#### Insertion order does not affect reading order
Records are stored sorted by `_ts`, so they come back in timestamp order whatever the order they were added in. Here the readings of minutes 0, 2 and 1 are added in that order (the reading of minute 1 arrived late) and are read back as 0, 1, 2:
```arduino
long long t0 = 1793640967000LL;                 // 2026-11-01 00:16:07 UTC, in epoch milliseconds
long long order[] = {0, 2, 1};                  // minutes 0, 2, 1: the reading of minute 1 is added last
for (int i = 0; i < 3; i++) {
  JsonDocument doc;
  doc["_ts"] = t0 + order[i] * 60000LL;
  doc["minute"] = order[i];
  quarkDB.addRecord("temps", doc.as<JsonObject>());
}
JsonDocument results;
quarkDB.getRecords("temps", "{}", &results);
serializeJson(results, Serial);
// [{"_ts":1793640967000,"minute":0},{"_ts":1793641027000,"minute":1},{"_ts":1793641087000,"minute":2}]
```
```  
cmd# QUARKDB>db.temps.add({"_ts" : 1793640967000 , "minute" : 0})
cmd# QUARKDB>db.temps.add({"_ts" : 1793641087000 , "minute" : 2})
cmd# QUARKDB>db.temps.add({"_ts" : 1793641027000 , "minute" : 1})
cmd# QUARKDB>db.temps.find({})
out# [
  {
    "_ts": 1793640967000,
    "minute": 0
  },
  {
    "_ts": 1793641027000,
    "minute": 1
  },
  {
    "_ts": 1793641087000,
    "minute": 2
  }
]
3/3 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
``` 
A plain list (created without `true`) would have returned them as minutes 0, 2, 1, in insertion order.
#### An empty record is not allowed on a timestamp
A record of a timestamp list must hold at least one field besides `_ts`. `{"_ts": 1793640967000}` carries no data, so it is refused when added, and an update must not strip a record down to its `_ts` either:
```arduino
JsonDocument empty;
empty["_ts"] = 1793640967000LL;
bool added = quarkDB.addRecord("temps", empty.as<JsonObject>());          // false: nothing besides "_ts"

JsonDocument noFields;                                                     // {}
int updated = quarkDB.updateRecords("temps", "{\"_ts\":1793640967000}", noFields.as<JsonObject>());   // -1: refused
```
```  
cmd# QUARKDB>db.temps.add({"_ts" : 1793640967000})
out# ERROR:Timestamp list needs at least one field besides "_ts" ->temps
Failed to add into ->temps

cmd# QUARKDB>db.temps.update({ "filter" : {"_ts" : 1793640967000} , "updateObj" : {} })
out# ERROR:Update needs at least one field besides "_ts" ->temps
ERROR: Could not update list

cmd# QUARKDB>db.temps.update({ "filter" : {"_ts" : 1793640967000} , "updateObj" : {"_ts" : 1793640967000} })
out# ERROR:Timestamp list needs at least one field besides "_ts" ->temps
ERROR: Could not update list
``` 
The stored record of minute 0 is untouched by all three; `find({"_ts" : 1793640967000})` still returns `{"_ts": 1793640967000, "minute": 0}`.

The [examples](examples) folder has three sketches for timestamp lists: `timestamp-series-write` (create, add, batch add, update, delete, max records), `timestamp-series-read` (ordered reads, time ranges, limits, count) and `timestamp-series-commandline` (the same through the `QUARKDB>` prompt).
### Add Records to a Timestamp List
The add API/CLI is unchanged; only the `_ts` validation is added. Records are stored best effort: of 10 records, the 2 without a valid `_ts` are discarded and the other 8 are stored.
#### Using API
```arduino 
JsonDocument doc;  
doc["_ts"] = 1793640967000;     // epoch milliseconds, integer
doc["temp"] = 23.4;  
doc["sensor"] = "s1";  
bool statusA = quarkDB.addRecord("temps", doc.as<JsonObject>());   // false when "_ts" is missing or invalid

// several readings at once (for example buffered while offline); stored sorted with a single rewrite
JsonDocument batch;
deserializeJson(batch, "[{\"_ts\":1793640969000,\"temp\":24.1},{\"temp\":1},{\"_ts\":1793640968000,\"temp\":23.8}]");
int stored = quarkDB.addRecords("temps", batch.as<JsonArray>());   // 2: the record without "_ts" is skipped
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.temps.add({"temp" : 23.4 , "_ts" : 1793640967000 , "sensor" : "s1"})
out# writing record {"_ts":1793640967000,"temp":23.4,"sensor":"s1"}
Successfully added to ->temps

cmd# QUARKDB>db.temps.add({"temp" : 23.4})
out# ERROR:Timestamp list needs a valid "_ts" (epoch ms integer) at root ->temps
Failed to add into ->temps

cmd# QUARKDB>db.temps.add({"_ts" : 1793640967000})
out# ERROR:Timestamp list needs at least one field besides "_ts" ->temps
Failed to add into ->temps

cmd# QUARKDB>db.temps.add([{"_ts" : 1793640969000 , "temp" : 24.1}, {"temp" : 1}, {"_ts" : 1793640968000 , "temp" : 23.8}])
out# ERROR:Skipping record without a valid "_ts" ->temps
writing record {"_ts":1793640968000,"temp":23.8}
writing record {"_ts":1793640969000,"temp":24.1}
Partially added 2/3 to ->temps
``` 
Adding a record with an existing `_ts` replaces that record, so a corrected reading simply overwrites the old one:
```  
cmd# QUARKDB>db.temps.add({"_ts" : 1793640967000 , "temp" : 23.9 , "sensor" : "s1"})
cmd# QUARKDB>db.temps.count()
out# Total Count -> 3 [max records set : 300, max single record size set : 500 ]
``` 
### Get Records from a Timestamp List
All the filters described above work unchanged; the results are always in ascending `_ts` order.
```  
cmd# QUARKDB>db.temps.find({"temp" : {"$gt" : 23.5}})
out# [
  {
    "_ts": 1793640967000,
    "temp": 23.9,
    "sensor": "s1"
  },
  {
    "_ts": 1793640968000,
    "temp": 23.8
  },
  {
    "_ts": 1793640969000,
    "temp": 24.1
  }
]
3/3 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
``` 
### Get Records within a Time Range
Returns the records with `startTime < _ts < endTime` (**both bounds exclusive**, epoch milliseconds) that match the selector, ordered by `_ts` ascending (`true` / `1`) or descending (`false` / `-1`).
Fails with `-1` / an error on a list that is not timestamp enabled.
#### Using API
```arduino 
JsonDocument results;  
// readings strictly between the two timestamps, newest first
int count = quarkDB.getRecords("temps", "{}", 1793640966999, 1793640969001, false, &results);
// with a selector and a row limit (the return value still counts every match)
int hot = quarkDB.getRecords("temps", "{\"temp\":{\"$gt\":23.5}}", 1793640966999, 1793640969001, true, &results, 10);
// the whole list, newest first: QUARKDB_TS_OPEN_START / QUARKDB_TS_OPEN_END lie outside every valid "_ts"
int all = quarkDB.getRecords("temps", "{}", QUARKDB_TS_OPEN_START, QUARKDB_TS_OPEN_END, false, &results);
serializeJson(results, Serial);
``` 
#### Command Line using Serial Monitor
`range(startTimeInMs, endTimeInMs, order)` where `order` is `1` (ascending, the default when omitted) or `-1` (descending).
```  
cmd# QUARKDB>db.temps.find({}).range(1793640966999, 1793640969001, -1)
out# [
  {
    "_ts": 1793640969000,
    "temp": 24.1
  },
  {
    "_ts": 1793640968000,
    "temp": 23.8
  },
  {
    "_ts": 1793640967000,
    "temp": 23.9,
    "sensor": "s1"
  }
]
3/3 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]

cmd# QUARKDB>db.temps.find({"sensor" : "s1"}).range(1793640967000, 1793640969000, 1)
out# []
0/0 Records Retrieved [max records set : 300 bytes, max single record size set : 500bytes ]
``` 
The last query is empty because both bounds are exclusive: 1793640967000 itself is not inside `(1793640967000, 1793640969000)`, and the only record inside has no `sensor` key.
### Update on a Timestamp List
`update` replaces whole documents, as on any list, with these timestamp rules:

| `updateObj` | Effect |
|---|---|
| without `_ts` (or `"_ts": null`) | Every matched record keeps its own `_ts`; all its other fields are replaced by the `updateObj` fields. Any number of matches is fine. |
| with a valid `_ts` | The selector must match **exactly one** record. It becomes `updateObj` stored at that `_ts` (moving if the `_ts` changed, and taking the place of a record that already holds it). Several matches are refused with `-1` before anything is written, since they cannot all take the same `_ts`. |
| with an invalid `_ts` | Refused with `-1`. |
| `{}`, `{"_ts": null}` or `{"_ts": ...}` alone | Refused with `-1`: the result would be a record holding nothing but its `_ts`. |

```  
cmd# QUARKDB>db.temps.update({ "filter" : {"temp" : {"$lt" : 24}} , "updateObj" : {"temp" : 23.7 , "checked" : true} })
out#  updating object1
 updating object2
Results Updated Count [2]

cmd# QUARKDB>db.temps.update({ "filter" : {"_ts" : 1793640968000} , "updateObj" : {"_ts" : 1793640968500 , "temp" : 23.7} })
out#  updating object1
Results Updated Count [1]

cmd# QUARKDB>db.temps.update({ "filter" : {} , "updateObj" : {"_ts" : 1793640968500 , "temp" : 0} })
out# ERROR:Selector matches 3 records; an update with "_ts" must match one ->temps
ERROR: Could not update list
``` 
```arduino
// correct a reading in place: "_ts" stays, the other fields are replaced
JsonDocument fix;
fix["temp"] = 23.7;
fix["checked"] = true;
int updated = quarkDB.updateRecords("temps", "{\"_ts\":1793640968000}", fix.as<JsonObject>());   // 1
```
### Delete on a Timestamp List
`delete` is unchanged. Gaps left in the series are fine; a later add with a timestamp in a gap is stored in order. Deleting by `_ts` is the retention idiom:
```  
cmd# QUARKDB>db.temps.delete({"_ts" : {"$lt" : 1793640968000}})
out# Results Deleted Count [1]
``` 
```arduino
// keep the last 24 hours only (nowMs: current epoch milliseconds, long long).
// The selector is built with ArduinoJson so the 64-bit value is formatted safely on every core.
JsonDocument selectorDoc;
selectorDoc["_ts"]["$lt"] = nowMs - 86400000LL;
String selector;
serializeJson(selectorDoc, selector);        // {"_ts":{"$lt":1793554567000}}
int removed = quarkDB.deleteRecords("temps", selector);
```
### Max Records on a Timestamp List
A list never holds more than the max records setting (`setMaxRecords()` / `set max_records=`, default 300). A batch is sorted and de-duplicated first, then walked in `_ts` order: a record that **replaces** a stored `_ts` never needs room, a **new** record is stored only while the list has room, the rest are discarded and reported (`ERROR:List full, max records 300 ->temps, skipping 2`). So of a batch that does not fit, the oldest new readings are the ones kept. `addRecord()` returns `false` when its record does not fit. Updates and deletes never need room; use a delete by `_ts` to make room.

### How Timestamp Lists are Stored
* `db.create("temps", true)` creates `/__quarkdb__/temps.jsonl` plus the marker file `/__quarkdb__/temps.ts`; the marker's presence is what makes the list timestamp enabled and it is removed with the list.
* The marker also caches the state of the list, `{"count":N,"last":T,"size":S}`: the record count, the newest `_ts` and the size of the list file they describe. A record newer than everything stored (the usual case for a logger) is therefore appended **without reading the list file**: the state says where the list ends and whether there is room. The state is only trusted while the list file still has size `S`, so a torn append, an uploaded file system image or a hand edited list file are noticed and the state rebuilt by one scan (an empty marker from an older QuarkDB version is handled the same way). It is written *before* an append and cleared *before* a rewrite installs its result, so after a power loss it can only ever overstate the list, never let a record be appended out of order. `count()` is answered from it too.
* Records are written with `_ts` as the first key (`{"_ts":1793640967000,...}`) so the timestamp of a stored line is read without parsing the whole document.
* Anything other than an in-order add (out of order, replacement, update) rewrites the list once through the same crash safe `.tmp` -> `.new` -> `.jsonl` sequence as update/delete, so the file is always one contiguous block sorted by `_ts` without holes or duplicates.
* Lines of a timestamp list without a valid `_ts` (for example a hand written file) are ignored by reads and counts and dropped by the next rewrite.

### Update Max Size for each Record
#### Using API
Pass the size in bytes
```arduino 
quarkDB.setMaxRecordSize(600);  
``` 
#### Command Line using Serial Monitor
```  
QUARKDB>set max_record_size=600  
```  
### Update Max Records for a List
Caps both what `find`/`getRecords` return by default and what a list can hold: `addRecord()` fails and `addRecords()` stores only the records that fit once a list holds this many records (see [Max Records on a Timestamp List](#max-records-on-a-timestamp-list) for how a timestamp batch is cut).
#### Using API
```arduino 
quarkDB.setMaxRecords(600);  
``` 
#### Command Line using Serial Monitor
```  
QUARKDB>set max_records=600  
```
For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue
