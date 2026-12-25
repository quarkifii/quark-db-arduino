


# QuarkDB API and Command Line Details

## Prerequisites and design guidelines
Read this section before sizing a project on QuarkDB; the operation
descriptions below refer back to it.

### 1. Available memory room for graceful operations
QuarkDB keeps its memory use independent of the size of a list: records are
streamed one at a time through a buffer of at most `maxRecordSize` bytes
(500 by default). Per operation, budget roughly:

| Operation | Heap it uses |
|-----------|--------------|
| find / count / add / update / delete / `exportList` / `exportAll` | one record buffer (`maxRecordSize`) + the parsed `JsonDocument` of one record (about 2 × its size) + the result document for find |
| `importList` | the whole input file + one parsed record + 8 KB headroom |
| `importAll` | the largest list section of the archive + one parsed record + 8 KB headroom |

The two imports are the only operations that load data into memory, and
they check the free heap for that budget *before* allocating (see
[Design notes](#3-design-notes)); if it is not there they are refused with
`ERROR:Not enough memory to load -><file> (needs N bytes, free M)` and
nothing is changed. Everything else is not gated: keep `maxRecordSize` at
the size your records really need, and keep a working margin of free heap
(`ESP.getFreeHeap()`) for your sketch and the network stack on top of the
8 KB headroom QuarkDB reserves. On an ESP8266 with WiFi up (about 40 KB
free) that means imports of files or list sections up to roughly 20–25 KB;
an ESP32 has far more room. Export large databases as one archive, but keep
individual lists small enough for `importAll` to load one at a time, or
split them.

### 2. Maximum lists allowed in the DB
The DB holds at most `maxListCount` lists (`setMaxListCount()`, default
100): `createList`, `importList` (when it creates a list) and `importAll`
refuse to go beyond it, and `exportAll` bundles at most that many. The
setting is capped at the hard limit `__QUARKDB_MAX_EXPORT_LISTS__` (1000),
the most lists one archive can describe. Set it to what your project needs:
a smaller value bounds the directory scans behind list creation and `show
lists`, the size of an archive's table of contents, and the number of files
SPIFFS has to manage (each list may briefly own three: `.jsonl`, `.tmp`,
`.new`). List names are 1 to 12 characters of letters, digits, `_` and `-`.

### 3. Design notes
**3.1 Streaming through one record buffer.** Every operation that reads a
list (find, count, update, delete, append to a compact list, both exports)
allocates one buffer of `min(file size, maxRecordSize)` bytes when it opens
the file and never grows it; nothing in QuarkDB relies on `malloc()`
returning `NULL`, which on a microcontroller crashes the board instead.
A record larger than the buffer is read through and skipped with an error,
and any operation that would have to drop it (update, delete, export,
import) is refused instead; raise `maxRecordSize` to get it back. A compact
list refuses to append a record larger than `maxRecordSize`, and imports
reject records larger than it, so the buffer is always enough for what
QuarkDB wrote itself. JSON lists do not enforce the size on append yet.

**3.2 Planned loading in the imports.** `importList` reads the size of its
file, `importAll` reads the archive's table of contents and takes the
largest list section. The block to load is then checked against the heap:
`ESP.getFreeHeap() >= block + 2 × maxRecordSize + 8 KB` and the block must
fit in one free block (`ESP.getMaxFreeBlockSize()` on ESP8266,
`ESP.getMaxAllocHeap()` on ESP32). Only then is it allocated, once.
`importAll` loads one list's byte range into that block, stages the list,
and moves on to the next range; the archive as a whole never has to fit.
The factor and the headroom can be tuned with build flags
`-D__QUARKDB_HEAP_PER_RECORD_BYTE__=2` and `-D__QUARKDB_HEAP_HEADROOM__=8192`.

**3.3 Cautious imports.** Both imports write to temporary files first and
validate everything (every record must parse and be a JSON object; a
compact file must end on a complete frame; an archive must match its table,
record counts and checksum). Only then are existing lists replaced, in the
same crash-safe `.tmp` → `.new` → install sequence as an update, so a bad
file, a full flash or a power loss before that point leaves the DB exactly
as it was, and a power loss during the install is completed on the next
access of each list.

**3.4 Limits and settings.**

| Setting | API / CLI | Default | Hard limit | Used for |
|---------|-----------|---------|------------|----------|
| max record size | `setMaxRecordSize(n)` / `set max_record_size=n` | 500 bytes | 65535 (one frame) | record buffer, import planning, compact append limit |
| max records | `setMaxRecords(n)` / `set max_records=n` | 300 | – | rows returned by the CLI `find` |
| max list count | `setMaxListCount(n)` / `set max_list_count=n` | 100 | `__QUARKDB_MAX_EXPORT_LISTS__` = 1000 | lists in the DB, lists in an archive |

**3.5 Storage.** All lists live in `/__quarkdb__/`; each is a JSON lines
file or, for compact lists, a MessagePack frame file with a 6 byte header.
Archives start with a table of byte ranges. The exact layouts are in
[Storage formats](#storage-formats) and implemented in
`src/utils/format_utils.h`.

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
By default QuarkDB allows 100 lists in the DB.  
Above defaults can be modified by relevant APIs as defined below; what they
mean for memory and limits is in [Design notes](#3-design-notes).

### Create a DB List
#### Using API
List name must be 1 to 12 characters (letters, digits, `_` and `-`)
```arduino
bool cStatus = quarkDB.createList("testMyList");  
if(cStatus)  {  
  Serial.println("Successfully added List");  
}else  {  
 Serial.println("Failed To add");  
} 
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.create("testMyList")
out# Successfully created ->testMyList  
``` 
### Create a Timestamp DB List
Use `createTimedList` to create a [timestamp series list](#timestamp-series-lists):
```arduino
bool cStatus = quarkDB.createTimedList("testMyList");
```
```  
cmd# QUARKDB>db.createTimedList("testMyList")
out# Successfully created ->testMyList [timestamp]
``` 
### Create a compact DB List
By default a list stores one JSON document per line in the file system.
A *compact* list stores the same documents as MessagePack bytes instead
(ArduinoJson `serializeMsgPack()` / `deserializeMsgPack()`), which takes
noticeably less flash space. Compact is chosen list by list when the list is
created; every other operation (add, find, count, update, delete, export..)
works the same on both kinds of lists. Lists created without the flag, and
lists created by earlier versions of QuarkDB, stay in JSON form.
See [Storage formats](#storage-formats) for the details.
#### Using API
```arduino
bool cStatus = quarkDB.createList("testMyList", true);  
if(cStatus)  {  
  Serial.println("Successfully added compact List");  
} 
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.create("testMyList", true)
out# Successfully created ->testMyList [compact]

``` 
### Show all DB Lists
#### Command Line using Serial Monitor
Compact lists are marked with `[compact]` and timestamp lists with `[timestamp]`
```  
cmd# QUARKDB>show lists
out# Lists found are..
sensors
testMyList [compact]
timeLIst [timestamp]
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
//Or limit returned rows explicitly
int limited = quarkDB.getRecords("testMyList" , "{}" , &results, 10);  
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
//Get All records with records having age equal to 23  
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
//Get All records with records having age greater than 22  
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
//Get All records with records having age greater than or equal to 22  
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
//Get All records with records having age less than 25  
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
//Get All records with records having age less than or equal to 25  
int count = quarkDB.getRecords("testMyList" , "{\"age\" : { \"$lte\" : 25 } }" , &results);  
serializeJson(results, Serial);  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.testMyList.find({"age" : {"$lte" : 25 }})  
out# [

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
### Json Paths for Nested Elements
Filters and aggregates address elements inside a document with a simple json path.
Only object members and array indexes are supported (no wildcards or expressions).
```
age                 top level element
person.age          element of a nested object
scores[0]           array element by index
a[0].b[5].c.f       any mix of the two
scores.0            an index as a dot segment also works
```
A path that is malformed or does not exist in a document simply does not match
that document. Brackets only index arrays; use a dot for object members.
Aggregate and group by paths are limited to 64 characters
(`__QUARKDB_MAX_JSON_PATH_LEN__`); longer ones are rejected with an error.
```  
cmd# QUARKDB>db.testMyList.find({"address.city" : "BLR"})
cmd# QUARKDB>db.testMyList.find({"scores[0]" : {"$gte" : 50 }})
```  
### Aggregate Functions
Aggregate one element over the records matched by a selector. The selector
accepts everything `find` / `getRecords` accept, and the element is a json path
as described above. The aggregate type is one of
```
Type   Value  Constant                 Result
MAX    1      QUARKDB_AGGREGATE_MAX    largest numeric value
MIN    2      QUARKDB_AGGREGATE_MIN    smallest numeric value
SUM    3      QUARKDB_AGGREGATE_SUM    sum of the numeric values
AVG    4      QUARKDB_AGGREGATE_AVG    average of the numeric values
COUNT  5      QUARKDB_AGGREGATE_COUNT  number of records having the element
```
The short names `MAX`, `MIN`, `SUM`, `AVG` and `COUNT` are usable in a sketch
as in the examples below; the `QUARKDB_AGGREGATE_*` constants or the numbers
1 to 5 mean the same.

Every aggregate value is reported rounded to two decimal places (`23.1`,
`4.43`); the CLI prints them as `23.10` and `4.43`, and drops the decimals when
they would be `.00` (`23` rather than `23.00`).

Rules applied to every matching record
* A record whose element is missing (or `null`) is skipped.
* `MAX`, `MIN`, `SUM` and `AVG` only use elements that are numbers (integer or
  floating point). Strings, booleans, objects and arrays are skipped.
* `COUNT` counts every record that has the element, whatever its type.
* `SUM` and `COUNT` of no record are `0`. `MAX`, `MIN` and `AVG` of no record
  have no value: the API returns `-1` and the CLI says so.
* Aggregates always read every matching record, the max records setting only
  limits what `find` returns.
* Memory is checked before work is done (see [Memory safety](#memory-safety)):
  a list whose records or groups do not fit in the free heap gives `-1` and
  an `ERROR: Not enough free memory ...` line on Serial instead of a reboot.

Suppose the list holds
```
{"name":"alice","age":30,"temp":23.4,"active":true,"address":{"city":"BLR"},"scores":[10,20,30]}
{"name":"bob","age":43,"temp":24.8,"active":false,"address":{"city":"DEL"},"scores":[5]}
{"name":"carol","age":46,"temp":25.8,"active":true,"address":{"city":"BLR"},"scores":[50,60]}
{"name":"dave","age":24,"temp":26.1,"active":false,"address":{"city":"MUM"},"scores":[1,2]}
{"name":"erin","age":36,"temp":25.9,"active":true,"address":{"city":"DEL"},"scores":[99]}
```
#### Using API
```arduino 
double getAggregate(String listName, String selector, String element, int aggregateType);
```
Returns the aggregate rounded to two decimals, or `-1` on error (unknown list,
invalid selector, empty element, invalid aggregate type) and when `MAX`, `MIN`
or `AVG` have no record to aggregate.
```arduino 
//Largest age of the records having age greater than 22  
double result = quarkDB.getAggregate("testMyList" , "{\"age\" : { \"$gt\" : 22 } }" , "age", MAX);   // 46
double youngest = quarkDB.getAggregate("testMyList" , "{}" , "age", MIN);                         // 24
double total = quarkDB.getAggregate("testMyList" , "{}" , "age", SUM);                            // 179
double average = quarkDB.getAggregate("testMyList" , "{}" , "age", AVG);                          // 35.8
double count = quarkDB.getAggregate("testMyList" , "{}" , "age", COUNT);                          // 5
//Floating point data and nested elements, array indexes
double maxTemp = quarkDB.getAggregate("testMyList" , "{}" , "temp", MAX);                         // 26.1
double avgTemp = quarkDB.getAggregate("testMyList" , "{\"address.city\" : \"BLR\"}" , "temp", AVG); // 24.6
double bestFirstScore = quarkDB.getAggregate("testMyList" , "{}" , "scores[0]", MAX);             // 99
double inBlr = quarkDB.getAggregate("testMyList" , "{\"address.city\" : \"BLR\"}" , "age", SUM);   // 76
``` 
Compare results to two decimals (for example `fabs(value - 24.6) < 0.01`)
rather than with `==`: float records are summed in double and the rounding
hides the last bits of single precision noise, but `24.6` itself has no exact
binary representation.
```arduino 
int getAggregate(String listName, String selector, String element, int aggregateType, double* result);
```
Same aggregate, also telling how many records were used. The value (rounded
the same way) is written to `*result` and the number of records that
contributed is returned, `-1` on error. A return of `0` means nothing was
aggregated (`*result` is then `0`). Use this form when values can legitimately
be `-1`, or to know how many records an average covers.
```arduino 
double avgAge = 0;
int records = quarkDB.getAggregate("testMyList" , "{}" , "age", AVG, &avgAge);   // records = 5, avgAge = 35.8
``` 
#### Command Line using Serial Monitor
Chain `.aggregate("TYPE" , "element")` after `find(...)`. The type name is not
case sensitive. Only the value is printed, with two decimals unless they are
`.00`.
```  
cmd# QUARKDB>db.testMyList.find({"age" : {"$gt" : 22 }}).aggregate("MAX" , "age")
out# 46
cmd# QUARKDB>db.testMyList.find({}).aggregate("AVG" , "age")
out# 35.80
cmd# QUARKDB>db.testMyList.find({}).aggregate("MAX" , "temp")
out# 26.10
cmd# QUARKDB>db.testMyList.find({"age" : {"$gt" : 30 }}).aggregate("AVG" , "age")
out# 41.67
cmd# QUARKDB>db.testMyList.find({}).aggregate("SUM" , "scores[0]")
out# 165
cmd# QUARKDB>db.testMyList.find({"age" : 99}).aggregate("SUM" , "age")
out# 0
cmd# QUARKDB>db.testMyList.find({"age" : 99}).aggregate("MAX" , "age")
out# No matching record with numeric element ->age
```  
The same constraints as the API apply to the command line
* The selector inside `find(...)` is any filter `find` accepts, and the element
  is a json path of at most 64 characters (`__QUARKDB_MAX_JSON_PATH_LEN__`). A
  longer element is refused before anything is read:
```  
cmd# QUARKDB>db.testMyList.find({}).aggregate("MAX" , "a.very.very.very.very.very.very.very.very.very.very.very.long.path.x")
out# ERROR:Aggregate element longer than 64 characters
```  
* Both arguments must be double quoted, the type must be one of the five:
```  
cmd# QUARKDB>db.testMyList.find({}).aggregate("MEDIAN" , "age")
out# ERROR:Invalid aggregate type ->MEDIAN. Use MAX, MIN, SUM, AVG or COUNT
cmd# QUARKDB>db.testMyList.find({}).aggregate(MAX , "age")
out# ERROR:Use aggregate("MAX|MIN|SUM|AVG|COUNT" , "element")
```  
* Every matching record is read, the `set max_records` limit only applies to
  what `find` prints.
* The heap is checked before each record is parsed (about twice the record's
  size must be free on top of the 4096 byte headroom, see
  [Memory safety](#memory-safety)). On a board low on memory the command stops
  instead of rebooting and tells why; free memory (or use smaller records) and
  run it again:
```  
cmd# QUARKDB>db.testMyList.find({}).aggregate("SUM" , "age")
out# ERROR: Not enough free memory to read a record of 2000 bytes
ERROR: Error reading list->testMyList (see messages above)
```  
### Aggregate Functions Grouped by an Element
The same aggregate computed separately for each distinct value of a second json
path, like SQL `GROUP BY`. The group element must be a string, number or
boolean; records where it is missing, an object or an array are skipped. The
groups are returned in the order they are first seen.
#### Using API
```arduino 
int getAggregateByGroup(String listName, String selector, String aggregateElement, String groupByElement, int aggregateType, JsonDocument* resultDocument);
```
`resultDocument` becomes an object with one member per group whose value is the
aggregate of that group rounded to two decimals, stored as an integer when it
has no fraction and as a floating point number otherwise. Returns the number
of groups, `-1` on error (the document is then an empty object).
```arduino 
JsonDocument results;  
//Largest age per city among the records having age greater than 22  
int groups = quarkDB.getAggregateByGroup("testMyList" , "{\"age\" : { \"$gt\" : 22 } }" , "age", "address.city" , MAX , &results);  
serializeJson(results, Serial);      // {"BLR":46,"DEL":43,"MUM":24}
double blrMax = results["BLR"].as<double>();   // 46
//Average per city: fractions are kept
quarkDB.getAggregateByGroup("testMyList" , "{}" , "age", "address.city" , AVG , &results);
serializeJson(results, Serial);      // {"BLR":38,"DEL":39.5,"MUM":24}
//Group by a number or boolean: the key is its json text
quarkDB.getAggregateByGroup("testMyList" , "{}" , "name", "scores[0]" , COUNT , &results);
serializeJson(results, Serial);      // {"10":1,"5":1,"50":1,"1":1,"99":1}
``` 
#### Command Line using Serial Monitor
Chain `.groupBy("element")` after `.aggregate(...)`. The output is the group
object inside an array.
```  
cmd# QUARKDB>db.testMyList.find({"age" : {"$gt" : 22 }}).aggregate("MAX" , "age").groupBy("address.city")
out# [

  {

    "BLR": 46,

    "DEL": 43,

    "MUM": 24

  }

]
cmd# QUARKDB>db.testMyList.find({}).aggregate("COUNT" , "name").groupBy("address.city")
out# [

  {

    "BLR": 2,

    "DEL": 2,

    "MUM": 1

  }

]
cmd# QUARKDB>db.testMyList.find({}).aggregate("AVG" , "age").groupBy("active")
out# [

  {

    "true": 37.33,

    "false": 33.5

  }

]
```  
Constraints on the command line, in addition to those of `.aggregate(...)`
* The group by element is a json path of at most 64 characters
  (`__QUARKDB_MAX_JSON_PATH_LEN__`):
```  
cmd# QUARKDB>db.testMyList.find({}).aggregate("MAX" , "age").groupBy("a.very.very.very.very.very.very.very.very.very.very.very.long.path.x")
out# ERROR:Group by element longer than 64 characters
```  
* The group by value must be a string, number or boolean; records where it is
  missing, an object or an array are skipped. Numbers and booleans become keys
  as their json text (`"30"`, `"true"`). With no group at all the output is
  `[{}]`.
* Only `.groupBy(..)` may follow `.aggregate(..)` and nothing may follow
  `.groupBy(..)`:
```  
cmd# QUARKDB>db.testMyList.find({}).aggregate("MAX" , "age").groupBy("address.city").groupBy("name")
out# ERROR:Nothing can follow groupBy(..) ->.groupBy("name")
```  
* Each group costs a little heap (a node plus the key). The heap is checked
  before every record is parsed and before every group is created, keeping
  the 4096 byte headroom (see [Memory safety](#memory-safety)). When a list
  has more distinct group values than the free memory allows the command
  stops with the number of groups it got to; narrow the `find(...)` selector
  or group by an element with fewer distinct values and run it again:
```  
cmd# QUARKDB>db.testMyList.find({}).aggregate("COUNT" , "name").groupBy("name")
out# ERROR: Not enough free memory for more aggregate groups (57 so far)
ERROR: Error reading list->testMyList (see messages above)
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
### Remove all Lists
#### Using API
Removes every list in the DB. Returns `false` if one of them could not be removed.
```arduino 
bool rStatus = quarkDB.removeAllLists();  
``` 
### Export a List to a File
Writes every record of a list to a file in the file system, either as JSON
lines (`isCompact` = `false`: one JSON document per line) or in the compact
format (`isCompact` = `true`, see [Storage formats](#storage-formats)). The
source list can be of either kind, so this also converts between the two
forms. The file name may be given with or without a leading `/`, must be at
most 31 characters and must not be inside `/__quarkdb__/` (the folder holding
the lists). An existing file is overwritten. If the export fails part way,
for example because the flash is full, the partial file is removed.
#### Using API
```arduino 
bool eStatus = quarkDB.exportList("testMyList", "outfile.jsonl", false);  
if(eStatus)  {  
  Serial.println("Successfully exported List");
 }  
// the same list as a compact file
bool eStatus2 = quarkDB.exportList("testMyList", "outfile.qdb", true);  
``` 
#### Command Line using Serial Monitor
The last argument may be left out and defaults to `false`
```  
cmd# QUARKDB>db.exportList("testMyList", "outfile.jsonl", false)
out# Successfully exported 3 records ->testMyList
cmd# QUARKDB>db.exportList("testMyList", "outfile.qdb", true)
out# Successfully exported 3 records ->testMyList
```  
### Import a List from a File
Replaces the list with the records of a file. `isCompact` tells the form of
the file: `false` for JSON lines, `true` for a compact file (typically one
written by `exportList(.., true)`). The list is created in the same form as
the file, so importing a compact file gives a compact list; export followed
by import is therefore the way to convert an existing list from one form to
the other. The import is cautious:
* the file is loaded into memory after checking that the heap can hold it
  (see [Design notes](#3-design-notes)), then read and checked completely
  into a temporary file next to the list. Every record must parse, must be
  a JSON object and must be no larger than the max record size; blank lines
  are ignored. A file in the wrong form for the flag, an invalid record or a
  compact file that ends in an incomplete record is rejected;
* only when every record has been written is the existing list replaced, in
  the same crash-safe way as an update. If the import fails for any reason
  (bad file, full flash, power loss while reading) the existing list is left
  exactly as it was and the temporary file is discarded;
* if a list of that name does not exist yet it is created, within the max
  list count;
* if the list has cloud sync enabled, its oplog is cleared and its sequence
  number moves on, so the next sync sends the cloud a full snapshot of the
  imported records (see [Cloud Import/Export Tasks](#cloud-importexport-tasks)).
#### Using API
```arduino 
bool iStatus = quarkDB.importList("testMyList", "inputfile.jsonl", false);  
if(iStatus)  {  
  Serial.println("Successfully imported List");
 }else{  
 Serial.println("Failed To import, existing list unchanged");
 }  
``` 
#### Command Line using Serial Monitor
The last argument may be left out and defaults to `false`
```  
cmd# QUARKDB>db.importList("testMyList", "inputfile.jsonl", false)
out# Successfully imported 3 records ->testMyList
cmd# QUARKDB>db.importList("testMyList", "inputfile.qdb", true)
out# Successfully imported 3 records ->testMyList
```  
### Export all Lists to one File
Writes every list, with its records and whether it is compact or timestamp, into a single
archive file in a compact form unique to QuarkDB (records are stored as
MessagePack; the archive ends with a record count and a checksum, see
[Storage formats](#storage-formats)). The same file name rules as for
`exportList` apply; an existing file is overwritten and a partial file is
removed on failure. Corrupt or incomplete records in a list are skipped.

To put only some lists in the archive, use
`DBReadProcessor::exportLists(path, names)` (lists in the given order; every
name must exist) or a cloud `pushExport` with a `"lists"` array (see
[Cloud Import/Export Tasks](#cloud-importexport-tasks)). The result has the
same format and can be read by `importAll`.
#### Using API
```arduino 
bool eStatus = quarkDB.exportAll("quarkdb-export.dm");  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.exportAll("quarkdb-export.dm")
out# Successfully exported 2 lists ->quarkdb-export.dm
```  
### Import all Lists from one File
Restores the DB from an archive written by `exportAll`: every list in the
archive is recreated in its original form (JSON, compact, or timestamp) with its records,
lists of the same name are replaced and lists that are not in the archive are
removed. Like `importList` it is cautious:
* the archive's table of contents is read and checked first, and the heap is
  checked for the largest list section (see [Design notes](#3-design-notes));
  then one list's bytes at a time are loaded and written to a temporary
  file. Every record, every list's record count, the total and the checksum
  are verified, so a file that is not a QuarkDB archive, is truncated, was
  corrupted or holds more lists than the max list count is rejected before
  any existing list is touched;
* the existing lists are only removed or replaced once all of that has
  succeeded. On any failure before that point (bad archive, full flash, power
  loss) the temporary files are discarded and the DB is left as it was;
* a power loss during the final replacement leaves each list either old or
  new; a list whose replacement was fully written is installed on its next
  access, as after an interrupted update;
* every imported list that has cloud sync enabled is sent to the cloud as a
  full snapshot on its next sync, as for `importList`.

To import only some lists of an archive, keeping every other list, use
`DBWriteProcessor::importLists(path, names)` or a cloud `pushImport` with a
`"lists"` array (see [Cloud Import/Export Tasks](#cloud-importexport-tasks)).
The whole archive is still verified; only the named lists are installed.
#### Using API
```arduino 
bool iStatus = quarkDB.importAll("quarkdb-export.dm");  
if(!iStatus)  {  
 Serial.println("Failed To import, existing lists unchanged");
 }  
``` 
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.importAll("quarkdb-export.dm")
out# Successfully imported 2 lists ->quarkdb-export.dm
```  
### Memory Safety
ESP boards have a few tens of kilobytes of heap and reboot when it runs out,
and would keep rebooting if the same command ran again on start up. QuarkDB
therefore checks the heap before every repeated allocation a command makes,
using the core's heap figures (`ESP.getFreeHeap()` and the largest free
block, `ESP.getMaxFreeBlockSize()` on ESP8266 / `ESP.getMaxAllocHeap()` on
ESP32, so a fragmented heap counts too):
* before parsing each record during `find`, `count`, `update`, `delete` and
  the aggregates (about twice the record's size is needed), and
* before creating each group of `getAggregateByGroup` / `.groupBy(..)`.

At least 4096 bytes (`__QUARKDB_MIN_FREE_HEAP__`) are always left free for
WiFi, TCP and Serial. When there is not enough room the operation stops with
`-1` (an update or delete leaves the list untouched) and prints the reason:
```
ERROR: Not enough free memory to read a record of 2000 bytes
ERROR: Not enough free memory for more aggregate groups (57 so far)
```
Recovery is a matter of freeing memory (or reducing record size / group
count) and running the command again; nothing is cached between calls.

Other limits that keep commands bounded:
```
List name                         1 to 12 characters
Aggregate / group by json path    1 to 64 characters   (__QUARKDB_MAX_JSON_PATH_LEN__)
Array index in a json path        up to 9 digits       (__QUARKDB_MAX_INDEX_DIGITS__)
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
bool cStatus = quarkDB.createTimedList("temps");
// later
bool isSeries = quarkDB.isTimestampList("temps");   // true only if the list exists and is timestamp enabled
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.createTimedList("temps")
out# Successfully created ->temps [timestamp]

cmd# QUARKDB>show lists
out# Lists found are..
temps [timestamp]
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
A plain list (created with `createList("temps")`) would have returned them as minutes 0, 2, 1, in insertion order.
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
* `db.createTimedList("temps")` creates `/__quarkdb__/temps.jsonl` plus the marker file `/__quarkdb__/temps.ts`; the marker's presence is what makes the list timestamp enabled and it is removed with the list.
* The marker also caches the state of the list, `{"count":N,"last":T,"size":S}`: the record count, the newest `_ts` and the size of the list file they describe. A record newer than everything stored (the usual case for a logger) is therefore appended **without reading the list file**: the state says where the list ends and whether there is room. The state is only trusted while the list file still has size `S`, so a torn append, an uploaded file system image or a hand edited list file are noticed and the state rebuilt by one scan (an empty marker from an older QuarkDB version is handled the same way). It is written *before* an append and cleared *before* a rewrite installs its result, so after a power loss it can only ever overstate the list, never let a record be appended out of order. `count()` is answered from it too.
* Records are written with `_ts` as the first key (`{"_ts":1793640967000,...}`) so the timestamp of a stored line is read without parsing the whole document.
* Anything other than an in-order add (out of order, replacement, update) rewrites the list once through the same crash safe `.tmp` -> `.new` -> `.jsonl` sequence as update/delete, so the file is always one contiguous block sorted by `_ts` without holes or duplicates.
* Lines of a timestamp list without a valid `_ts` (for example a hand written file) are ignored by reads and counts and dropped by the next rewrite.
* Cloud backup works for timestamp lists exactly as for plain lists (oplog, deltas, snapshots, restore). Their messages carry `"ts":true` so the cloud applies the timestamp rules, and a restore must keep the list sorted by `_ts` (see [Restore from Cloud](#restore-from-cloud) and [Messages](#messages)).

### Update Max Size for each Record
#### Using API
Pass the size in bytes. Records are read one at a time into a buffer of at
most this size, and the imports plan their memory with it (see
[Design notes](#3-design-notes)). A compact list refuses to add a record
whose MessagePack form is larger than this, and imports reject records
larger than it; existing JSON lists do not enforce it on add yet.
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
### Update Max List Count
The number of lists the DB may hold, see
[Maximum lists allowed in the DB](#2-maximum-lists-allowed-in-the-db).
Values above the hard limit are capped at it; `getMaxListCount()` returns
the value in effect.
#### Using API
```arduino 
quarkDB.setMaxListCount(20);  
``` 
#### Command Line using Serial Monitor
```  
QUARKDB>set max_list_count=20  
out#  Successfully set to 20
```

### Update Max List Count
The number of lists the DB may hold, see
[Maximum lists allowed in the DB](#2-maximum-lists-allowed-in-the-db).
Values above the hard limit are capped at it; `getMaxListCount()` returns
the value in effect.
#### Using API
```arduino 
quarkDB.setMaxListCount(20);  
``` 
#### Command Line using Serial Monitor
```  
QUARKDB>set max_list_count=20  
out#  Successfully set to 20
```
## Storage formats
All lists live in `/__quarkdb__/<listName>.jsonl` in the file system. Next to
a list file there may be a `<listName>.ts` marker (timestamp list, see
[How Timestamp Lists are Stored](#how-timestamp-lists-are-stored)), a
`<listName>.cache` marker ([Cached Lists](#cached-lists)) and, with cloud
sync, `<listName>.sync` and `<listName>.oplog`
([Oplog and Rollover](#oplog-and-rollover)).

**JSON list (default).** One JSON document per line, terminated by `\r\n`,
exactly as written by ArduinoJson `serializeJson()`. The file has no header;
a file written by an earlier version of QuarkDB is a JSON list. A timestamp
list is a JSON list sorted by `_ts`, with `_ts` as the first key of every line.

**Compact list** (`createList(name, true)`). A 6 byte header
`C1 51 44 42 43 01` (`0xC1 "QDBC" 0x01`) followed by one frame per record:
```
[uint16 length, little endian][length bytes of MessagePack][uint16 length]
```
The record bytes are produced by ArduinoJson `serializeMsgPack()` and read
back with `deserializeMsgPack()`. The repeated length lets `addRecord()` check
in constant time that the previous append completed; a record cut short by a
power loss is ignored by reads and dropped when the list is next appended to
or rewritten, just like a torn line in a JSON list. `0xC1` is the one byte
MessagePack never uses, so a compact file is never mistaken for JSON.

**Exported list files** (`exportList`) use exactly the same two formats, so a
JSON export is a regular `.jsonl` file usable with other tools and a compact
export can be copied straight back with `importList(.., true)`.

**Archive** (`exportAll` / `importAll`). A 6 byte header `0xC1 "QDBA" 0x01`
followed by a table of contents, one section per list and a trailer:
```
[uint16 listCount]
listCount entries of 26 bytes:
  [uint8 nameLength][12 bytes name, zero padded][uint8 flags]   bit 0 = compact, bit 1 = timestamp
  [uint32 start][uint32 end][uint32 recordCount]                byte range of the list's section
sections, contiguous and in table order (the first starts right after the table):
  [uint16 length][MessagePack][uint16 length] ...               one frame per record
'E' [uint32 recordCount][uint32 checksum]                        trailer
```
Integers are little endian. The checksum is FNV-1a (32 bit) over every byte
after the header up to and including the trailer's `recordCount`. The table
lets `importAll` load one list's bytes at a time (see
[Design notes](#3-design-notes)); `exportAll` reads every list twice, once
to measure the sections for the table and once to write them. An archive
bundles at most `maxListCount` lists, never more than
`__QUARKDB_MAX_EXPORT_LISTS__` (1000). The formats are implemented in
`src/utils/format_utils.h`.

An archive may also hold only some lists (`exportLists`, cloud `pushExport`
with `"lists"`); the format is the same. `importLists` / cloud `pushImport`
with `"lists"` verifies every section and the checksum but installs only the
named lists (see [Cloud Import/Export Tasks](#cloud-importexport-tasks)).

## Cached Lists
By default every read of a list scans its file on SPIFFS. A plain JSON list
can instead be marked as a *cached list*: its records are loaded into memory
on the first read/write after it is enabled and every
`getRecords()`/`getRecordCount()` is then answered from memory without
touching the file system. Writes (`addRecord()`, `addRecords()`,
`updateRecords()`, `deleteRecords()`) still go to the file first, so nothing
is lost on a reset, and the memory copy is kept in step afterwards.

Caching applies to plain JSON lists only (`enableCachedList()` returns
`false` for compact and timestamp lists). Aggregates (`getAggregate()`,
`getAggregateByGroup()`) always stream from SPIFFS. Replacing a list via
`importList()` or `importAll()` unloads the list from memory and removes its
`.cache` marker. A cloud restore (`restoreFromCloud()` or automatic) only
drops the memory copy: the cache stays enabled and the next access loads the
restored records.

Because the heap of an ESP8266/ESP32 is small, the cache is bounded by two
limits shared by all cached lists:

| Limit | Default | System limit ESP8266 | System limit ESP32 |
|-------|---------|----------------------|--------------------|
| Max cached lists (`setMaxCachedList`) | 2 | 4 | 8 |
| Max cached record bytes across all lists (`setMaxCacheRecordsSize`) | 4096 | 16384 | 65536 |

The size of a list in the cache is the number of bytes of its records' JSON
text (the same bytes that are stored on file, without line endings).
A value passed to the setters above the system limit is clamped to the
system limit (a `WARN:` line is printed on Serial).

Behaviour when a limit is reached:

* Enabling the cache of a list that does not fit never fails: the list stays
  enabled but is served from the file (`isListCached()` returns `false`).
* When a record added to a cached list makes the cache cross the size
  limit, the write still succeeds and the record is on file, but the list
  drops out of memory and turns into a file stored list. Nothing of it
  stays in memory until the next read/write of that list, which checks the
  limits again and, if the list fits by then (records were deleted, another
  list was disabled, a limit was raised), caches it again.
* Disabling the cache of a list frees its memory and it stays a file stored
  list until `enableCachedList()` is called again.
* Lowering a limit below what is in memory drops the most recently enabled
  lists first; they stay enabled and come back when they fit.
* Besides the two limits, a list is only loaded (or grown) when the free
  heap (`ESP.getFreeHeap()`) stays above a headroom of 8192 bytes on ESP8266
  / 16384 bytes on ESP32 afterwards, so caching never starves the sketch.
  Like the limits, low heap turns the list into a file stored list without
  any error, until a later access finds enough heap again.
* The setting is persisted: enabling the cache of a list creates an empty
  marker file `/__quarkdb__/<list>.cache` next to the list file. Nothing is
  scanned or loaded at start-up: the first read/write of a list after a
  reset finds its marker and, if the limits and the heap allow it, loads the
  list then. Only the limits are RAM only and go back to their defaults;
  set them in `setup()`. `disableCachedList()`, `deleteList()`,
  `importList()`, and `importAll()` remove the marker; a cloud restore keeps it.

The records of a cached list are held as JSON objects (one `JsonDocument`
per list whose root is an array of the records), not as text. A filter such
as `{"age" : 23}` is applied straight to those objects, exactly as it is to
the records read from the file, and the matches are copied into the result
document as objects. No file is opened and nothing is parsed on a read.
Results are identical to the file based reads, including their order.

### Cached list API summary
All cached list methods of `QuarkDB` (see `QuarkDB.h`), with their CLI
equivalent where one exists:

| API | Returns | CLI | Purpose |
|-----|---------|-----|---------|
| `bool enableCachedList(String listName)` | `false` if the list does not exist, is compact/timestamp, or marker write fails | `db.enableCache("list")` | Enables (and persists) the cache of a plain list; loads it if it fits |
| `bool disableCachedList(String listName)` | `false` if the list does not exist or its cache was not enabled | `db.disableCache("list")` | Disables the cache, frees the memory, removes the marker |
| `bool isCachedListEnabled(String listName)` | `true` if the cache of the list is enabled, loaded or not | - | Enabled state, from the marker and list files, without loading |
| `bool isListCached(String listName)` | `true` if the records are in memory right now | - | Whether reads are currently served from memory |
| `void setMaxCachedList(int maxCachedList)` | - | `db.setMaxCachedList(n)` | Max lists in memory at the same time, clamped to the system limit |
| `void setMaxCacheRecordsSize(int maxCachedRecordsSize)` | - | `db.setMaxCacheRecordsSize(n)` | Max record bytes in memory across all lists, clamped to the system limit |
| `int getMaxCachedList()` | current list limit | `show cache` | |
| `int getMaxCacheRecordsSize()` | current byte limit | `show cache` | |
| `int getCachedListCount()` | lists in memory right now | `show cache` | |
| `int getCacheRecordsSize()` | record bytes in memory right now | `show cache` | |
| `String getCacheStatus()` | status report, see below | `show cache` | Limits, totals and the state of every list used since the reset |

### Enable the cache of a List
#### Using API
`bool enableCachedList(String listName)`

Call it after `createList()`. Returns `false` if the list does not exist,
is compact or timestamp-enabled, or the marker file could not be written.
Returns `true` even when the list does not fit in the cache limits yet; use
`isListCached()` to know whether it is really held in memory. The setting
survives a reset, so calling it again on an already enabled list is harmless.
```arduino
bool cStatus = quarkDB.createList("testMyList");
bool eStatus = quarkDB.enableCachedList("testMyList");
if(eStatus) {
  Serial.println("Cache enabled");
}
if(quarkDB.isListCached("testMyList")) {
  Serial.println("List is held in memory");
}
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.enableCache("testMyList")
out# INFO:List cached ->testMyList [1 records, 24 bytes]
Successfully enabled cache ->testMyList
```
Reads and counts of a cached list are tagged in the CLI:
```  
cmd# QUARKDB>db.testMyList.count()
out# Total Count -> 1 [max records set : 300, max single record size set : 500 ] [cached]
```
### Disable the cache of a List
#### Using API
`bool disableCachedList(String listName)`

Frees the memory of the list, removes the persisted setting and serves the
list from the file until `enableCachedList()` is called again. Returns
`false` if the list does not exist or its cache was not enabled. Works
right after a reset too, without loading the list.
```arduino
bool dStatus = quarkDB.disableCachedList("testMyList");
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.disableCache("testMyList")
out# Successfully disabled cache ->testMyList
```
### Check whether the cache of a List is enabled
#### Using API
`bool isCachedListEnabled(String listName)`

`true` if the cache of the list is enabled, i.e. the marker file and the
list exist (and it is a plain JSON list), whether or not the list has been
loaded since the reset. Nothing is loaded by this call. `false` for a missing list.
```arduino
if(!quarkDB.isCachedListEnabled("testMyList")) {
  quarkDB.enableCachedList("testMyList");
}
```
#### Command Line using Serial Monitor
Not available as a command; `show cache` lists the lists used since the reset.

### Check whether a List is held in memory
#### Using API
`bool isListCached(String listName)`

`true` only while the records of the list are in memory, i.e. its cache is
enabled, it has been read or written since the reset and it fits in the
limits and the free heap. An enabled list that does not fit returns `false`
and is served from the file.
```arduino
if(quarkDB.isListCached("testMyList")) {
  Serial.println("Reads are served from memory");
}
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>show cache
out# ...
testMyList : cached [1 records, 24 bytes]
```
### Set the maximum number of cached Lists
#### Using API
`void setMaxCachedList(int maxCachedList)` / `int getMaxCachedList()`

Maximum number of lists held in memory at the same time. Default 2,
clamped to the system limit (4 on ESP8266, 8 on ESP32); negative values
mean 0. Lowering it below what is in memory drops the most recently enabled
lists first (they stay enabled). The limit is not persisted: set it in
`setup()`.
```arduino
quarkDB.setMaxCachedList(2);
int maxLists = quarkDB.getMaxCachedList();  // 2
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.setMaxCachedList(2)
out# Successfully set max cached lists -> 2 [system limit : 4]
```
### Set the maximum number of cached record bytes
#### Using API
`void setMaxCacheRecordsSize(int maxCachedRecordsSize)` / `int getMaxCacheRecordsSize()`

Maximum number of record bytes (JSON text of the records) held in memory,
all cached lists together. Default 4096, clamped to the system limit (16384
bytes on ESP8266, 65536 bytes on ESP32); negative values mean 0. Lowering it
below what is in memory drops lists until the cache fits. The limit is not
persisted: set it in `setup()`.
```arduino
quarkDB.setMaxCacheRecordsSize(2048);
int maxBytes = quarkDB.getMaxCacheRecordsSize();  // 2048
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.setMaxCacheRecordsSize(2048)
out# Successfully set max cache records size -> 2048 bytes [system limit : 16384 bytes]
```
### Cache usage
#### Using API
`int getCachedListCount()` / `int getCacheRecordsSize()`

How many lists, and how many record bytes, are in memory right now. Both
are 0 after a reset until a cached list is read or written.
```arduino
int cachedLists = quarkDB.getCachedListCount();     // lists held in memory
int cachedBytes = quarkDB.getCacheRecordsSize();    // record bytes held in memory
```
#### Command Line using Serial Monitor
Part of the first line of `show cache`, see below.

### Cache status report
#### Using API
`String getCacheStatus()`

One line with the limits and the totals, then one line per list used since
the reset: `cached [<records> records, <bytes> bytes]` when it is in memory,
`enabled, file stored only` when it is enabled but does not fit (or has not
been loaded yet). Same text as the `show cache` command.
```arduino
Serial.println(quarkDB.getCacheStatus());
```
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>show cache
out# Cache status [max lists : 2, max records size : 2048 bytes, cached lists : 1, cached records size : 24 bytes]
testMyList : cached [1 records, 24 bytes]
otherList : enabled, file stored only
```
Lists enabled before a reset show up here once they have been read or
written after it.

## Storage formats
All lists live in `/__quarkdb__/<listName>.jsonl` in the file system.

**JSON list (default).** One JSON document per line, terminated by `\r\n`,
exactly as written by ArduinoJson `serializeJson()`. The file has no header;
a file written by an earlier version of QuarkDB is a JSON list.

**Compact list** (`createList(name, true)`). A 6 byte header
`C1 51 44 42 43 01` (`0xC1 "QDBC" 0x01`) followed by one frame per record:
```
[uint16 length, little endian][length bytes of MessagePack][uint16 length]
```
The record bytes are produced by ArduinoJson `serializeMsgPack()` and read
back with `deserializeMsgPack()`. The repeated length lets `addRecord()` check
in constant time that the previous append completed; a record cut short by a
power loss is ignored by reads and dropped when the list is next appended to
or rewritten, just like a torn line in a JSON list. `0xC1` is the one byte
MessagePack never uses, so a compact file is never mistaken for JSON.

**Exported list files** (`exportList`) use exactly the same two formats, so a
JSON export is a regular `.jsonl` file usable with other tools and a compact
export can be copied straight back with `importList(.., true)`.

**Archive** (`exportAll` / `importAll`). A 6 byte header `0xC1 "QDBA" 0x01`
followed by a table of contents, one section per list and a trailer:
```
[uint16 listCount]
listCount entries of 26 bytes:
  [uint8 nameLength][12 bytes name, zero padded][uint8 flags]   flags bit 0 = compact, bit 1 = timestamp
  [uint32 start][uint32 end][uint32 recordCount]                byte range of the list's section
sections, contiguous and in table order (the first starts right after the table):
  [uint16 length][MessagePack][uint16 length] ...               one frame per record
'E' [uint32 recordCount][uint32 checksum]                        trailer
```
Integers are little endian. The checksum is FNV-1a (32 bit) over every byte
after the header up to and including the trailer's `recordCount`. The table
lets `importAll` load one list's bytes at a time (see
[Design notes](#3-design-notes)); `exportAll` reads every list twice, once
to measure the sections for the table and once to write them. An archive
bundles at most `maxListCount` lists, never more than
`__QUARKDB_MAX_EXPORT_LISTS__` (1000). The formats are implemented in
`src/utils/format_utils.h`.

## Cloud Backup over MQTT
The device copy of a list is the master. The cloud keeps a backup snapshot
of every list with sync enabled and applies the deltas the device publishes.
Changes made while offline accumulate in a per list **oplog** on flash and
are sent on the next connection. The device can also pull the cloud copy
back, on demand or automatically after a flash wipe.

The cloud side (a service that stores the snapshot and ops and answers the
device) is out of scope of this library; the message formats it has to speak
are listed below. A full sketch is in `examples/cloud-sync`.

### Include
```arduino
#include <PubSubClient.h>        // https://github.com/knolleary/pubsubclient
#include <QuarkDB.h>
#include <QuarkMqttTransport.h>  // QuarkTransport over PubSubClient (optional header)
```
`QuarkMqttTransport.h` is not included by `QuarkDB.h`, so PubSubClient is
only needed by sketches that use cloud backup. Any other MQTT client can be
used by implementing the `QuarkTransport` interface from `QuarkTransport.h`
(`connected()`, `publish()`, `subscribe()`, optional `maxPayloadSize()`);
`QuarkDB.h` includes it together with the sync configuration types
(`QuarkSyncConfig`, `QuarkListSyncOptions`, `QuarkRestoreMode`).

### Enable Sync
```arduino
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
QuarkMqttTransport transport(mqtt);   // QuarkMqttTransport(mqtt, /*retained=*/false)

QuarkSyncConfig syncConfig;
syncConfig.publishTopic = "devices/esp-1/quarkdb/out";   // device -> cloud
syncConfig.subscribeTopic = "devices/esp-1/quarkdb/in";  // cloud -> device (MQTT wildcards allowed)
syncConfig.maxOplogBytes = 4096;          // per list oplog cap on flash (default 4096)
syncConfig.maxPayloadBytes = 1024;        // largest MQTT payload built (default 1024)
syncConfig.restoreOnMismatch = true;      // cloud copy wins on a mismatch (default, see below)
syncConfig.queryTimeoutMs = 30000;        // re-query if the cloud never answered, backing off up to 8x (0 = never)
// limits against a misbehaving cloud (defaults shown)
syncConfig.maxInboundBytes = 1024;        // longer inbound messages are dropped unparsed
syncConfig.maxRestoreBytes = 65536;       // a restore staging more than this is aborted
syncConfig.restoreTimeoutMs = 60000;      // a restore whose chunks stop coming is abandoned
syncConfig.minCloudRequestIntervalMs = 5000;  // cloud "request" messages served at most once per interval per list

mqtt.setBufferSize(syncConfig.maxPayloadBytes + 64);   // PubSubClient defaults to 256 bytes
mqtt.setCallback([](char* topic, uint8_t* payload, unsigned int length) {
  quarkDB.handleMessage(topic, payload, length);
});

bool status = quarkDB.enableSync(&transport, syncConfig);
```
Returns `false` if the transport is `NULL`, a topic is empty or a byte limit
is below 64. `disableSync()` detaches the transport; changes keep being
logged. `isSyncEnabled()` tells whether a transport is attached.

`maxPayloadBytes` is capped further by what the transport can carry
(`QuarkMqttTransport` reports the PubSubClient buffer size minus the topic
and header). A single record must fit in it.

### Enable Sync for a List
```arduino
quarkDB.enableListSync("config");                      // inherit restoreOnMismatch
QuarkListSyncOptions options;
options.restore = QUARK_RESTORE_ON_MISMATCH;            // or QUARK_RESTORE_NEVER, QUARK_RESTORE_INHERIT
quarkDB.enableListSync("telemetry", options);
```
The list must exist (up to `__QUARKDB_MAX_SYNC_LISTS__` = 8 lists may have sync enabled). The first call creates `/__quarkdb__/<list>.sync` with
a random **instance id** that identifies this incarnation of the list to the
cloud. From then on every `addRecord()`, `updateRecords()`,
`deleteRecords()` and `deleteList()` (API or CLI) appends an entry with a
**sequence number** and the operation type to `/__quarkdb__/<list>.oplog`.
Sync settings persist on flash, so after a reboot changes are logged before
`enableListSync()` is called again; calling it again only updates the
options. `enableSync()` is not required for logging, only for publishing.

Each list name also remembers, in `.sync`, the **history** of instance ids
this device deleted on purpose with `deleteList()` (the newest 8) and a
**lost** flag, set when `createList()` runs while the metadata still holds a
live instance, i.e. the list file disappeared without `deleteList()`
(corruption, manual removal). With that, the cloud's answer to a `query` is
classified and the restore option only applies where a restore is actually
the right thing:

| cloud holds | meaning | device does |
|-------------|---------|-------------|
| the current instance | normal | sends the missing ops (or a snapshot after a rollover) |
| any instance not in the history, list file gone here | file lost, nothing local to lose | always restores |
| the current instance, local list `lost` | file lost and created again: a mismatch | restores with `restoreOnMismatch`, otherwise pushes a snapshot |
| an instance in the history | deleted on purpose, cloud was never told | never restores, whatever the option: pushes a snapshot (or `drop` if the list no longer exists) |
| an instance it never issued | another list of the same name, a wiped flash, another device's copy | restores with `restoreOnMismatch`, otherwise pushes a snapshot |
| nothing | | pushes a snapshot |

One setting decides who wins on a mismatch: `QuarkSyncConfig::restoreOnMismatch`,
which a list can override with `QuarkListSyncOptions::restore`:
* `restoreOnMismatch = true` (the default), `QUARK_RESTORE_ON_MISMATCH`: the
  cloud copy replaces the local list. The device adopts its instance id and
  sequence number. This is what rebuilds a list after a flash wipe when the
  sketch already created it again in `setup()`. Changes made while the
  restore is running are applied on top; records that were already in the
  local list before are replaced.
* `restoreOnMismatch = false`, `QUARK_RESTORE_NEVER`: the local list wins and
  a snapshot of it overwrites the cloud copy, **even if it is new and empty**.
* `QUARK_RESTORE_INHERIT` (default of a list): use `restoreOnMismatch`.

An instance this device deleted on purpose is never restored automatically,
whatever the option. A deleted list keeps the ids in its history after the
`drop` was sent, until a `status` shows the cloud holds none of them, so a
list created again under the same name is never mistaken for a wiped one.

An automatic restore that fails (the snapshot never arrives within
`restoreTimeoutMs`, or is refused) is not tried again by the following
answers, which would loop; the list waits, with its local changes kept in
the oplog, until the next `syncCloud()` or `restoreFromCloud()`.

The history is cleared as soon as the cloud is known to hold the current
instance (it holds one copy per name, so older ids can no longer come back).
`restoreFromCloud()` is explicit and always honoured.

```arduino
bool on = quarkDB.isListSyncEnabled("config");
quarkDB.disableListSync("config");   // removes the oplog and metadata; the cloud copy is left as is
```
`disableListSync()` leaves a small `/__quarkdb__/<list>.off` marker, also if
the list is deleted later: its cloud copy is then neither restored nor dropped.
`enableListSync()` removes it.

### Sync on Connection
```arduino
if (mqtt.connect("esp-1")) {
  int lists = quarkDB.syncCloud();
}
```
Call it every time the MQTT connection is (re)established. It subscribes to
`subscribeTopic` and publishes a `query` for every synced list; the cloud
answers with a `status` and the device then sends what is missing. Returns
the number of lists queried, `-1` when offline or sync is not enabled.
Lists deleted while offline are queried too (with an empty `inst`): if the
cloud still holds an instance from the history the device sends a `drop`
for it. A list waiting for restore chunks is left alone.

**Lists only the cloud has.** The first `syncCloud()` after a boot also
publishes `queryLists`, and the cloud answers with the names of all lists it
holds (`cloudLists`). For each one:

| on this device | what happens |
|----------------|--------------|
| synced, or deleted with `deleteList()` | nothing here: the list's own `query` settles it (for a deleted one: `drop`) |
| exists, but is not synced | left alone on both sides |
| sync was switched off with `disableListSync()` | cloud copy left alone |
| not there | **restored** as the `listType` that was backed up, with sync enabled |

So a device whose flash was wiped gets all its lists back, whatever
`restoreOnMismatch` says. A list that does not fit (`setMaxListCount()`,
`__QUARKDB_MAX_SYNC_LISTS__`, free flash) is skipped with a message on Serial
and stays in the cloud. A restore that did not finish starts over with the
next `syncCloud()` or boot. Without an answer the question is repeated 3 times
by `reportStatus()`, then again on the next `syncCloud()`.

While the connection is up every change is published right away (after a
`query`/`status` round trip if the cloud state is not known yet). Changes
made while offline, or whose publish failed, stay in the oplog and are sent
on the next `syncCloud()` or with the next change.

Nothing blocks: after `syncCloud()` a list is in state `queried` and changes
made before the `status` arrives are only logged, never pushed blindly. The
answer comes in through `handleMessage()` (i.e. `mqtt.loop()`), and the
accumulated entries go out in order then. If no answer arrives within
`queryTimeoutMs`, `reportStatus()` (called in `loop()`) or the next change
sends a new `query`, without waiting for the next `syncCloud()`. Every
retry that is not answered doubles the wait, up to 8 × `queryTimeoutMs`
(`__QUARKDB_SYNC_QUERY_BACKOFF_MAX__`). An answer to *any* query sent
during the same wait is accepted, so a cloud that answers late is not
ignored. A query that could not be published is retried the same way.

Instance ids are exchanged on every handshake: the `query` carries the
device's id, the `status` the cloud's. After a flash wipe the recreated list
gets a new id, the cloud still answers with the old one, and that mismatch
is where `restoreOnMismatch` decides between pulling the backup (the device
then adopts the cloud id and sequence number) and pushing the new, empty list.

### Handle Cloud Messages
```arduino
void onMqttMessage(char* topic, uint8_t* payload, unsigned int length) {
  if (quarkDB.isQuarkDBMessage(topic, payload, length)) {
    if (quarkDB.handleMessage(topic, payload, length)) {
      return;
    }
  }
  // ... other topics
}
```
`isQuarkDBMessage(topic, payload, length)` and `isQuarkDBMessage(const char* topic, String payload)` parse the payload as JSON and return `true` when it is a JSON object with `"__quarkdb__msg__": true` (within `maxInboundBytes`), or `false` otherwise.

`handleMessage(const char* topic, String payload)` is available too. Returns
`true` if the message was on the subscribe topic, well formed, for a synced
list and handled.

### Defensive Behaviour
The device is the only party that starts an exchange. Nothing loops, polls
or retries on its own: every outbound message is caused by a local write,
by `syncCloud()`, or by exactly one inbound message the device was waiting
for. Against a misbehaving cloud:
* a `status` is only acted on while the list is waiting for one (state
  `queried`), only if it carries the `mid` of a query sent during that wait,
  and only once (an ignored `status` is reported on Serial with the reason);
  anything else is ignored. An `ack` can only move the known cloud position
  forward, only for a `mid` the device published, and never sends anything;
* a `request` is served at most once per `minCloudRequestIntervalMs` per
  list, never during a restore, and a `lost` list answers no request or ack
  at all (it needs the `query`/`status` decision first);
* `snapshot` chunks are only accepted while a restore is pending, in order,
  with an instance id, up to `maxRestoreBytes`, and within
  `restoreTimeoutMs` of the request, and the staged copy replaces the list
  only when the `crc`/`count` of the last chunk match; anything else is
  refused and the staging file is removed, the local list untouched. A failed
  automatic restore is not retried before the next `syncCloud()` (or an
  explicit `restoreFromCloud()`);
* inbound payloads longer than `maxInboundBytes` are dropped before they
  are parsed; messages for unknown or invalid list names or unknown types are
  ignored;
* the only unsolicited re-send is a `query` for a list still waiting for its
  `status`, at most once per `queryTimeoutMs`, doubling up to 8 × that while
  it stays unanswered.

### Restore from Cloud
```arduino
int status = quarkDB.restoreFromCloud("config");   // 1 requested, 0 offline, -1 list not synced
```
Publishes a `restore` request; the cloud answers with `snapshot` chunks that
`handleMessage()` stages in `/__quarkdb__/<list>.rst`. The last chunk must
carry the integrity check of the whole snapshot, `crc` and `count` (see
Messages); the device computes both while staging and **only installs the
staged file** (with the same crash-safe swap as updates) **when they
match**. A mismatch or a missing checksum discards the staged copy and
leaves the local list untouched. Snapshots that were not requested are
ignored.

The device adopts the cloud's instance id and the `seq` the snapshot
carries, and its next op is numbered `seq + 1`. The cloud must therefore
send its current `seq` (a JSON integer) in the snapshot. A snapshot without
it is still installed, but the device keeps its own sequence number and
queries the cloud right away; changes wait for that answer.

Local changes made while the restore was pending are not lost: once the
cloud copy is installed, their oplog entries are applied to it in order
(add, update and delete through the normal write path) and published as
ops of the adopted instance. When the cloud held the list's own instance,
every local change after the cloud's `seq` is replayed this way. Changes
that rolled out of the oplog (`maxOplogBytes`) cannot be replayed and are
reported with a `WARN:` line. Importing the list (`importList`,
`importAll`, `pushImport`) while a restore is pending cancels the restore.

### Sync Status
```arduino
JsonDocument info;
if (quarkDB.getSyncInfo("config", &info)) {
  // info["list"], info["inst"], info["seq"], info["cloudSeq"], info["state"] ("unknown" | "queried" | "insync" | "restoring"),
  // info["pending"] (oplog entries the cloud does not have), info["restore"], info["history"], info["lost"],
  // info["queryMid"] / info["restoreMid"] (open request the device waits an answer for, 0 = none), info["syncEnabled"]
}
```

### Report Status
```arduino
void loop() {
  mqtt.loop();
  quarkDB.reportStatus();
}
```
Call `reportStatus()` in `loop()`. Once `enableSync(&transport, config)` has attached a transport and topics, it publishes a `dbStatus` report every 30 seconds while connected (starting 30 seconds after `enableSync()`), regardless of whether any list has `enableListSync()` enabled or `disableSync()` was called. Returns `true` when a report was published, `false` otherwise.

No report is sent after a boot until the cloud answered `queryLists` and the
lists only it has are restored: the report would show a wiped device as empty.
A report that became due, or a `getReport`, is sent right after. The wait ends
without that when `queryLists` stays unanswered after its 3 repeats (4 minutes
with the default `queryTimeoutMs`) or a restore exceeds `restoreTimeoutMs`.

The cloud can also request an immediate report at any time by sending `{"__quarkdb__msg__":true,"type":"getReport"}` on `subscribeTopic`, which triggers `dbStatus` immediately and resets the 30-second timer.

If the payload exceeds `maxPayloadBytes` (or the transport's buffer limit), `dbStatus` is split into chunked messages carrying `i` (0-based chunk index) and `last` (`true` on the final chunk); chunk `0` carries `storage`, `syncConfig` (`isSyncEnabled`, `maxOplogBytes`, `maxPayloadBytes`, `restoreOnMismatch`, `queryTimeoutMs`, `maxInboundBytes`, `maxRestoreBytes`, `restoreTimeoutMs`, `minCloudRequestIntervalMs`, `cloudTasksEnabled`, `taskChunkBytes`) and `coreConfig` (`maxRecord`, `maxRecordSize`, `maxListCount`, `maxCachedList`, `maxCacheRecordsSize`, `filterSize`, `updateCmdSize`), and `listConfig` (`listName`, `type` in `jsonl`/`compact`/`cached`/`timestamp`, `recordCount`, `isListSyncEnabled`, `state`, `seq`, `cloudSeq`, `pending`) is distributed across chunks without document data.

### Oplog and Rollover
* `/__quarkdb__/<list>.sync`: `{"inst":"...","seq":N,"restore":R,"hist":"id1,id2","lost":1,"idx":N}`
* `/__quarkdb__/<list>.oplog`: one line per change, oldest first
  ```
  {"seq":1,"op":"add","doc":{"name":"alice","age":30,"_idx":1}}
  {"seq":2,"op":"update","sel":{"_idx":{"$in":[1]}},"doc":{"name":"alice","age":31},"n":1,"q":{"age":30}}
  {"seq":3,"op":"delete","sel":{"_idx":{"$in":[1]}},"n":1,"q":{"name":"alice"}}
  {"seq":4,"op":"drop"}
  ```
  `q`, the selector the change was made with, stays on the device: it is
  used to replay the change on a restored copy.
* **Record ids.** Every record of a list with sync enabled is stored with a
  number under the reserved root key `_idx`: unique in the list, never
  changed, never used again. Updates and deletes name the changed records to
  the cloud by it, so the cloud never has to evaluate a data selector. `_idx`
  is internal: it is left out of `getRecords()` and exports, and one in a
  document you pass in is ignored. It takes about 10 to 15 bytes per record.
  Records without one (stored before sync was enabled, imported, or restored
  from a copy that had none) are all numbered by the first update or delete
  after that, which is sent as a snapshot.
* When an append would exceed `maxOplogBytes` the oldest entries are dropped
  (rollover). If the cloud later reports a sequence number that is no longer
  in the oplog, or any other gap is found, the device sends the current
  snapshot instead of the deltas. An entry larger than the cap is numbered
  but not stored, which also results in a snapshot.
* The sequence counter in `.sync` is only refreshed every 32 changes (and
  whenever an entry could not be stored); the newest oplog line carries the
  real value and the counter is reconciled from it on load, so a change
  costs one extra flash write, not two.

### Messages
All messages are JSON objects with `"__quarkdb__msg__": true` (added to every
outbound message by the device), `type`, `list`, and `inst`. `maxPayloadBytes` applies to every message the device sends.

Every message the device publishes carries a numeric **message id** `mid`
(unique per message, starting at a random value on each boot). The cloud
correlates its answers to it, which is what keeps late or reordered answers
from being applied to the wrong request:
* a `status` must carry the `mid` of the query it answers; only an answer
  to a query of the wait the device is currently in is acted on, and only
  once. A late answer to a query of an earlier wait (before the list was
  last in sync) is ignored;
* every `snapshot` chunk answering a `restore` must carry the `mid` of that
  `restore`; chunks of a superseded request are refused;
* an `ack` names the `mid` of the `op` (or final `snapshot` chunk) it
  acknowledges. The device maps it back to the sequence number that message
  carried (it keeps the last 8 published messages per list) and moves the
  known cloud position forward only, so acks can arrive in any order;
  unknown, repeated or older mids change nothing.

Device to cloud, on `publishTopic`:
| Message | Meaning |
|---------|---------|
| `{"__quarkdb__msg__":true,"type":"query","list":"config","inst":"a1","seq":12,"mid":101}` | What does the cloud hold for this list? `inst` is `""` for a list the device deleted. |
| `{"__quarkdb__msg__":true,"type":"op","list":"config","inst":"a1","seq":13,"mid":102,"op":"add","doc":{...}}` | One oplog entry. `op` is `add` (`doc`), `update` (`sel`, `doc`, `n`), `delete` (`sel`, `n`) or `drop` (the list was deleted; `inst` is the deleted instance). `sel` is always `{"_idx":{"$in":[4,7]}}`: the ids of the `n` changed records, never a data selector. `add` and `snapshot` documents carry their `_idx`; store it and return it unchanged. On `update` each selected record is replaced by `doc` but **keeps its own `_idx`**. |
| `{"__quarkdb__msg__":true,"type":"snapshot","list":"config","inst":"a1","seq":13,"mid":103,"i":0,"last":true,"docs":[...],"crc":3421780262,"count":7}` | Full copy in chunks of at most `maxPayloadBytes`, each with its own `mid`. Chunk `0` replaces the cloud copy; the chunk with `last` commits it at `seq` and carries the integrity check: `count` documents in total and `crc`, the CRC-32 (IEEE, same as zlib's `crc32()`) over every document in compact JSON form followed by `\n`, in order, across all chunks. |
| `{"__quarkdb__msg__":true,"type":"restore","list":"config","inst":"a1","seq":13,"mid":104}` | Please send your copy as `snapshot` chunks carrying this `mid`. |
| `{"__quarkdb__msg__":true,"type":"queryLists","mid":106}` | Which lists do you hold? Sent by the first `syncCloud()` after a boot. Answer with `cloudLists`. |
| `{"__quarkdb__msg__":true,"type":"dbStatus","mid":105,"i":0,"last":true,"storage":{...},"syncConfig":{"isSyncEnabled":true,...},"coreConfig":{...},"listConfig":[...]}` | Device status report sent every 30s by `reportStatus()` or immediately on `getReport`. `syncConfig.isSyncEnabled` reflects `isSyncEnabled()`. Chunked via `i`/`last` when exceeding `maxPayloadBytes` (`storage`/`syncConfig`/`coreConfig` on chunk `0`; `listConfig` entries across chunks without record data). |

Cloud to device, on `subscribeTopic`:
| Message | Meaning |
|---------|---------|
| `{"__quarkdb__msg__":true,"type":"cloudLists","mid":106,"i":0,"last":true,"lists":[{"list":"config","inst":"a1","seq":12,"listType":"timestamp"}]}` | Answer to `queryLists`: every list you hold, no records. `mid` is the one of the question. Split it into chunks of at most `maxInboundBytes` (see `dbStatus`), numbered by `i` from 0, `last` only on the final one; an empty `lists` if there are none. `inst` and `seq` as in `status`; `listType` is the `type` last seen in `listConfig`, left out if the list was never reported. |
| `{"__quarkdb__msg__":true,"type":"status","list":"config","inst":"a1","seq":10,"mid":101}` | Answer to the `query` with that `mid`, acted on only while the device waits for it. `inst` `""` means the cloud has no copy. The device classifies `inst` against its current id, its history of deleted ids and the `lost` flag (table above) and sends the missing ops, a snapshot, a `restore` or a `drop`. Same instance and `seq` equal: nothing to do. |
| `{"__quarkdb__msg__":true,"type":"ack","list":"config","mid":102}` | Acknowledges the message published with that `mid` (`inst` optional, must match if present). Moves the known cloud position forward to the seq that message carried, never backwards; never triggers a resend. |
| `{"__quarkdb__msg__":true,"type":"request","list":"config","inst":"a1","from":34,"to":45}` | The cloud found a gap and asks for a range. Handled like a `status` with `seq` = `from - 1`: the device replays from `from` to its latest entry, or sends a snapshot when its oplog no longer reaches back to `from` (rolled over) or `from` is beyond what it ever issued. Throttled by `minCloudRequestIntervalMs`. |
| `{"__quarkdb__msg__":true,"type":"snapshot","list":"config","inst":"a1","seq":13,"mid":104,"i":0,"last":true,"listType":"compact","docs":[...],"crc":...,"count":...}` | Answer to `restore`, same shape as above, every chunk carrying the `mid` of the `restore`. Chunks must arrive in order starting at `0`; `inst` is read from chunk `0`. The last chunk must carry `crc` and `count` computed as above; the device compares them with what it staged and installs the copy only on a match. Documents are compacted by the device before hashing, so the cloud's wire formatting does not matter, but the documents must be the compact strings it received from the device (key order and number formatting are part of the checksum). `listType` (chunk `0`) is the type of the backed up list as last reported in `dbStatus` (`listConfig[].type`); the device restores the list as that type. |
| `{"__quarkdb__msg__":true,"type":"getReport"}` | Asks the device to immediately publish `dbStatus` (bypassing and resetting the 30-second `reportStatus()` timer). |

For any issue please reach out to support@quarkifi.com or raise an issue

## Cloud Backup over MQTT
The device copy of a list is the master. The cloud keeps a backup snapshot
of every list with sync enabled and applies the deltas the device publishes.
Changes made while offline accumulate in a per list **oplog** on flash and
are sent on the next connection. The device can also pull the cloud copy
back, on demand or automatically after a flash wipe.

The cloud side (a service that stores the snapshot and ops and answers the
device) is out of scope of this library; the message formats it has to speak
are listed below. A full sketch is in `examples/cloud-sync`. The same topic
pair also carries the server driven import/export tasks, see
[Cloud Import/Export Tasks](#cloud-importexport-tasks).

### Include
```arduino
#include <PubSubClient.h>        // https://github.com/knolleary/pubsubclient
#include <QuarkDB.h>
#include <QuarkMqttTransport.h>  // QuarkTransport over PubSubClient (optional header)
#include <QuarkEspHttpClient.h>  // only for cloud import/export tasks (optional header)
```
`QuarkMqttTransport.h` is not included by `QuarkDB.h`, so PubSubClient is
only needed by sketches that use cloud backup. Any other MQTT client can be
used by implementing the `QuarkTransport` interface from `QuarkTransport.h`
(`connected()`, `publish()`, `subscribe()`, optional `maxPayloadSize()`);
`QuarkDB.h` includes it together with the sync configuration types
(`QuarkSyncConfig`, `QuarkListSyncOptions`, `QuarkRestoreMode`).

### Enable Sync
```arduino
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
QuarkMqttTransport transport(mqtt);   // QuarkMqttTransport(mqtt, /*retained=*/false)

QuarkSyncConfig syncConfig;
syncConfig.publishTopic = "devices/esp-1/quarkdb/out";   // device -> cloud
syncConfig.subscribeTopic = "devices/esp-1/quarkdb/in";  // cloud -> device (MQTT wildcards allowed)
syncConfig.maxOplogBytes = 4096;          // per list oplog cap on flash (default 4096)
syncConfig.maxPayloadBytes = 1024;        // largest MQTT payload built (default 1024)
syncConfig.restoreOnMismatch = true;      // cloud copy wins on a mismatch (default, see below)
syncConfig.queryTimeoutMs = 30000;        // re-query if the cloud never answered, backing off up to 8x (0 = never)
// limits against a misbehaving cloud (defaults shown)
syncConfig.maxInboundBytes = 1024;        // longer inbound messages are dropped unparsed
syncConfig.maxRestoreBytes = 65536;       // a restore staging more than this is aborted
syncConfig.restoreTimeoutMs = 60000;      // a restore whose chunks stop coming is abandoned
syncConfig.minCloudRequestIntervalMs = 5000;  // cloud "request" messages served at most once per interval per list
// cloud import/export tasks (defaults shown, see Cloud Import/Export Tasks)
syncConfig.taskChunkBytes = 2048;         // bytes per HTTP request, at least 64
syncConfig.taskMaxBytes = 262144;         // largest archive pushImport accepts
syncConfig.taskRetries = 3;               // retries per chunk
syncConfig.taskTimeoutMs = 600000;        // longest a task may run
syncConfig.allowHttp = false;             // https:// only

mqtt.setBufferSize(syncConfig.maxPayloadBytes + 64);   // PubSubClient defaults to 256 bytes
mqtt.setCallback([](char* topic, uint8_t* payload, unsigned int length) {
  quarkDB.handleMessage(topic, payload, length);
});

bool status = quarkDB.enableSync(&transport, syncConfig);
```
Returns `false` if the transport is `NULL`, a topic is empty, a byte limit
is below 64 or `taskChunkBytes` is below 64. `disableSync()` detaches the transport; changes keep being
logged. `isSyncEnabled()` tells whether a transport is attached.

`maxPayloadBytes` is capped further by what the transport can carry
(`QuarkMqttTransport` reports the PubSubClient buffer size minus the topic
and header). A single record must fit in it.

### Enable Sync for a List
```arduino
quarkDB.enableListSync("config");                      // inherit restoreOnMismatch
QuarkListSyncOptions options;
options.restore = QUARK_RESTORE_ON_MISMATCH;            // or QUARK_RESTORE_NEVER, QUARK_RESTORE_INHERIT
quarkDB.enableListSync("telemetry", options);
```
The list must exist. The first call creates `/__quarkdb__/<list>.sync` with
a random **instance id** that identifies this incarnation of the list to the
cloud. From then on every `addRecord()`, `updateRecords()`,
`deleteRecords()` and `deleteList()` (API or CLI) appends an entry with a
**sequence number** and the operation type to `/__quarkdb__/<list>.oplog`.
Sync settings persist on flash, so after a reboot changes are logged before
`enableListSync()` is called again; calling it again only updates the
options. `enableSync()` is not required for logging, only for publishing.

Each list name also remembers, in `.sync`, the **history** of instance ids
this device deleted on purpose with `deleteList()` (the newest 8) and a
**lost** flag, set when `createList()` runs while the metadata still holds a
live instance, i.e. the list file disappeared without `deleteList()`
(corruption, manual removal). With that, the cloud's answer to a `query` is
classified and the restore option only applies where a restore is actually
the right thing:

| cloud holds | meaning | device does |
|-------------|---------|-------------|
| the current instance | normal | sends the missing ops (or a snapshot after a rollover) |
| any instance not in the history, list file gone here | file lost, nothing local to lose | always restores |
| the current instance, local list `lost` | file lost and created again: a mismatch | restores with `restoreOnMismatch`, otherwise pushes a snapshot |
| an instance in the history | deleted on purpose, cloud was never told | never restores, whatever the option: pushes a snapshot (or `drop` if the list no longer exists) |
| an instance it never issued | another list of the same name, a wiped flash, another device's copy | restores with `restoreOnMismatch`, otherwise pushes a snapshot |
| nothing | | pushes a snapshot |

One setting decides who wins on a mismatch: `QuarkSyncConfig::restoreOnMismatch`,
which a list can override with `QuarkListSyncOptions::restore`:
* `restoreOnMismatch = true` (the default), `QUARK_RESTORE_ON_MISMATCH`: the
  cloud copy replaces the local list. The device adopts its instance id and
  sequence number. This is what rebuilds a list after a flash wipe when the
  sketch already created it again in `setup()`. Changes made while the
  restore is running are applied on top; records that were already in the
  local list before are replaced.
* `restoreOnMismatch = false`, `QUARK_RESTORE_NEVER`: the local list wins and
  a snapshot of it overwrites the cloud copy, **even if it is new and empty**.
* `QUARK_RESTORE_INHERIT` (default of a list): use `restoreOnMismatch`.

An instance this device deleted on purpose is never restored automatically,
whatever the option. A deleted list keeps the ids in its history after the
`drop` was sent, until a `status` shows the cloud holds none of them, so a
list created again under the same name is never mistaken for a wiped one.

An automatic restore that fails (the snapshot never arrives within
`restoreTimeoutMs`, or is refused) is not tried again by the following
answers, which would loop; the list waits, with its local changes kept in
the oplog, until the next `syncCloud()` or `restoreFromCloud()`.

The history is cleared as soon as the cloud is known to hold the current
instance (it holds one copy per name, so older ids can no longer come back).
`restoreFromCloud()` is explicit and always honoured.

```arduino
bool on = quarkDB.isListSyncEnabled("config");
quarkDB.disableListSync("config");   // removes the oplog and metadata; the cloud copy is left as is
```
`disableListSync()` leaves a small `/__quarkdb__/<list>.off` marker, also if
the list is deleted later: its cloud copy is then neither restored nor dropped.
`enableListSync()` removes it.

### Sync on Connection
```arduino
if (mqtt.connect("esp-1")) {
  int lists = quarkDB.syncCloud();
}
```
Call it every time the MQTT connection is (re)established. It subscribes to
`subscribeTopic` and publishes a `query` for every synced list; the cloud
answers with a `status` and the device then sends what is missing. Returns
the number of lists queried, `-1` when offline or sync is not enabled.
Lists deleted while offline are queried too (with an empty `inst`): if the
cloud still holds an instance from the history the device sends a `drop`
for it. A list waiting for restore chunks is left alone.

**Lists only the cloud has.** The first `syncCloud()` after a boot also
publishes `queryLists`, and the cloud answers with the names of all lists it
holds (`cloudLists`). For each one:

| on this device | what happens |
|----------------|--------------|
| synced, or deleted with `deleteList()` | nothing here: the list's own `query` settles it (for a deleted one: `drop`) |
| exists, but is not synced | left alone on both sides |
| sync was switched off with `disableListSync()` | cloud copy left alone |
| not there | **restored** as the `listType` that was backed up, with sync enabled |

So a device whose flash was wiped gets all its lists back, whatever
`restoreOnMismatch` says. A list that does not fit (`setMaxListCount()`,
`__QUARKDB_MAX_SYNC_LISTS__`, free flash) is skipped with a message on Serial
and stays in the cloud. A restore that did not finish starts over with the
next `syncCloud()` or boot. Without an answer the question is repeated 3 times
by `reportStatus()`, then again on the next `syncCloud()`.

While the connection is up every change is published right away (after a
`query`/`status` round trip if the cloud state is not known yet). Changes
made while offline, or whose publish failed, stay in the oplog and are sent
on the next `syncCloud()` or with the next change.

Nothing blocks: after `syncCloud()` a list is in state `queried` and changes
made before the `status` arrives are only logged, never pushed blindly. The
answer comes in through `handleMessage()` (i.e. `mqtt.loop()`), and the
accumulated entries go out in order then. If no answer arrives within
`queryTimeoutMs`, `reportStatus()` (called in `loop()`) or the next change
sends a new `query`, without waiting for the next `syncCloud()`. Every
retry that is not answered doubles the wait, up to 8 × `queryTimeoutMs`
(`__QUARKDB_SYNC_QUERY_BACKOFF_MAX__`). An answer to *any* query sent
during the same wait is accepted, so a cloud that answers late is not
ignored. A query that could not be published is retried the same way.

Instance ids are exchanged on every handshake: the `query` carries the
device's id, the `status` the cloud's. After a flash wipe the recreated list
gets a new id, the cloud still answers with the old one, and that mismatch
is where `restoreOnMismatch` decides between pulling the backup (the device
then adopts the cloud id and sequence number) and pushing the new, empty list.

### Handle Cloud Messages
```arduino
void onMqttMessage(char* topic, uint8_t* payload, unsigned int length) {
  if (quarkDB.isQuarkDBMessage(topic, payload, length)) {
    if (quarkDB.handleMessage(topic, payload, length)) {
      return;
    }
  }
  // ... other topics
}
```
`isQuarkDBMessage(topic, payload, length)` and `isQuarkDBMessage(const char* topic, String payload)` parse the payload as JSON and return `true` when it is a JSON object with `"__quarkdb__msg__": true` (within `maxInboundBytes`), or `false` otherwise.

`handleMessage(const char* topic, String payload)` is available too. Returns
`true` if the message was on the subscribe topic, well formed, for a synced
list and handled.

### Defensive Behaviour
The device is the only party that starts an exchange. Nothing loops, polls
or retries on its own: every outbound message is caused by a local write,
by `syncCloud()`, or by exactly one inbound message the device was waiting
for. Against a misbehaving cloud:
* a `status` is only acted on while the list is waiting for one (state
  `queried`), only if it carries the `mid` of a query sent during that wait,
  and only once (an ignored `status` is reported on Serial with the reason);
  anything else is ignored. An `ack` can only move the known cloud position
  forward, only for a `mid` the device published, and never sends anything;
* a `request` is served at most once per `minCloudRequestIntervalMs` per
  list, never during a restore, and a `lost` list answers no request or ack
  at all (it needs the `query`/`status` decision first);
* `snapshot` chunks are only accepted while a restore is pending, in order,
  with an instance id, up to `maxRestoreBytes`, and within
  `restoreTimeoutMs` of the request, and the staged copy replaces the list
  only when the `crc`/`count` of the last chunk match; anything else is
  refused and the staging file is removed, the local list untouched. A failed
  automatic restore is not retried before the next `syncCloud()` (or an
  explicit `restoreFromCloud()`);
* inbound payloads longer than `maxInboundBytes` are dropped before they
  are parsed; messages for unknown or invalid list names or unknown types are
  ignored;
* the only unsolicited re-send is a `query` for a list still waiting for its
  `status`, at most once per `queryTimeoutMs`, doubling up to 8 × that while
  it stays unanswered.

### Restore from Cloud
```arduino
int status = quarkDB.restoreFromCloud("config");   // 1 requested, 0 offline, -1 list not synced
```
Publishes a `restore` request; the cloud answers with `snapshot` chunks that
`handleMessage()` stages in `/__quarkdb__/<list>.rst`. The last chunk must
carry the integrity check of the whole snapshot, `crc` and `count` (see
Messages); the device computes both while staging and **only installs the
staged file** (with the same crash-safe swap as updates) **when they
match**. A mismatch or a missing checksum discards the staged copy and
leaves the local list untouched. Snapshots that were not requested are
ignored.

The device adopts the cloud's instance id and the `seq` the snapshot
carries, and its next op is numbered `seq + 1`. The cloud must therefore
send its current `seq` (a JSON integer) in the snapshot. A snapshot without
it is still installed, but the device keeps its own sequence number and
queries the cloud right away; changes wait for that answer.

Local changes made while the restore was pending are not lost: once the
cloud copy is installed, their oplog entries are applied to it in order
(add, update and delete through the normal write path) and published as
ops of the adopted instance. When the cloud held the list's own instance,
every local change after the cloud's `seq` is replayed this way. Changes
that rolled out of the oplog (`maxOplogBytes`) cannot be replayed and are
reported with a `WARN:` line. Importing the list (`importList`,
`importAll`, `pushImport`) while a restore is pending cancels the restore.

The list is restored as the type the cloud sends in `listType` of chunk `0`,
whatever type the local list has: `jsonl`, `cached`, `compact` or
`timestamp`. The cloud knows it from the `type` of the list in `listConfig`
of the `dbStatus` reports. It should store that type with its copy only while
the entry has `"state":2` (in sync): after a flash wipe the recreated list
may be reported with another type before it was restored. `jsonl` does not
switch off the cache of a list that is cached locally. Without a `listType`
(or with an unknown one) the form of the local list is kept (the last known
one if the flash was formatted while the sketch runs). The list has to exist
or be known to the device, see above. The documents are the same for all:
* a plain JSON list gets the documents as JSON lines;
* a compact list stays compact (the documents are written as MessagePack
  frames behind the compact header);
* a timestamp list stays a timestamp list: the documents must come in
  ascending `_ts` order (across chunks too), each with a valid, unique `_ts`
  and at least one other field, as `snapshot` messages from the device list
  them. They are stored with `_ts` first and the list's cached state is
  rebuilt. A snapshot that breaks these rules is refused and the local list
  is left untouched, since an unsorted list would break range reads.

A snapshot with more documents than the max records setting
(`setMaxRecords()`) is refused for every list form.

### Sync Status
```arduino
JsonDocument info;
if (quarkDB.getSyncInfo("config", &info)) {
  // info["inst"], info["seq"], info["cloudSeq"], info["state"] ("unknown" | "queried" | "insync" | "restoring"),
  // info["pending"] (oplog entries the cloud does not have), info["restore"], info["history"], info["lost"],
  // info["queryMid"] / info["restoreMid"] (open request the device waits an answer for, 0 = none), info["syncEnabled"]
}
```

### Report Status
```arduino
void loop() {
  mqtt.loop();
  quarkDB.reportStatus();
}
```
Call `reportStatus()` in `loop()`. Once `enableSync(&transport, config)` has attached a transport and topics, it publishes a `dbStatus` report every 30 seconds while connected (starting 30 seconds after `enableSync()`), regardless of whether any list has `enableListSync()` enabled or `disableSync()` was called. Returns `true` when a report was published, `false` otherwise.

No report is sent after a boot until the cloud answered `queryLists` and the
lists only it has are restored: the report would show a wiped device as empty.
A report that became due, or a `getReport`, is sent right after. The wait ends
without that when `queryLists` stays unanswered after its 3 repeats (4 minutes
with the default `queryTimeoutMs`) or a restore exceeds `restoreTimeoutMs`.

The cloud can also request an immediate report at any time by sending `{"__quarkdb__msg__":true,"type":"getReport"}` on `subscribeTopic`, which triggers `dbStatus` immediately and resets the 30-second timer.

If the payload exceeds `maxPayloadBytes` (or the transport's buffer limit), `dbStatus` is split into chunked messages carrying `i` (0-based chunk index) and `last` (`true` on the final chunk); chunk `0` carries `storage`, `syncConfig` (`isSyncEnabled`, `maxOplogBytes`, `maxPayloadBytes`, `restoreOnMismatch`, `queryTimeoutMs`, `maxInboundBytes`, `maxRestoreBytes`, `restoreTimeoutMs`, `minCloudRequestIntervalMs`, `cloudTasksEnabled`, `taskChunkBytes`) and `coreConfig` (`maxRecord`, `maxRecordSize`, `maxListCount`, `maxCachedList`, `maxCacheRecordsSize`, `filterSize`, `updateCmdSize`), and `listConfig` (`listName`, `type` in `jsonl`/`compact`/`cached`/`timestamp`, `recordCount`, `isListSyncEnabled`, `state`, `seq`, `cloudSeq`, `pending`) is distributed across chunks without document data.

### Oplog and Rollover
* `/__quarkdb__/<list>.sync`: `{"inst":"...","seq":N,"restore":R,"hist":"id1,id2","lost":1,"idx":N}`
* `/__quarkdb__/<list>.oplog`: one line per change, oldest first
  ```
  {"seq":1,"op":"add","doc":{"name":"alice","age":30,"_idx":1}}
  {"seq":2,"op":"update","sel":{"_idx":{"$in":[1]}},"doc":{"name":"alice","age":31},"n":1,"q":{"age":30}}
  {"seq":3,"op":"delete","sel":{"_idx":{"$in":[1]}},"n":1,"q":{"name":"alice"}}
  {"seq":4,"op":"drop"}
  ```
  `q`, the selector the change was made with, stays on the device: it is
  used to replay the change on a restored copy.
* **Record ids.** Every record of a list with sync enabled is stored with a
  number under the reserved root key `_idx`: unique in the list, never
  changed, never used again. Updates and deletes name the changed records to
  the cloud by it, so the cloud never has to evaluate a data selector. `_idx`
  is internal: it is left out of `getRecords()` and exports, and one in a
  document you pass in is ignored. It takes about 10 to 15 bytes per record.
  Records without one (stored before sync was enabled, imported, or restored
  from a copy that had none) are all numbered by the first update or delete
  after that, which is sent as a snapshot.
* When an append would exceed `maxOplogBytes` the oldest entries are dropped
  (rollover). If the cloud later reports a sequence number that is no longer
  in the oplog, or any other gap is found, the device sends the current
  snapshot instead of the deltas. An entry larger than the cap is numbered
  but not stored, which also results in a snapshot.
* An import replaces the list wholesale: `importList()`, `importAll()`,
  `importLists()` and a cloud `pushImport` clear the oplog of every imported
  list that has sync enabled and move its sequence number on, so the next
  sync finds the gap and sends a full snapshot (right away when connected).
* The sequence counter in `.sync` is only refreshed every 32 changes (and
  whenever an entry could not be stored); the newest oplog line carries the
  real value and the counter is reconciled from it on load, so a change
  costs one extra flash write, not two.

### Messages
All messages are JSON objects with `"__quarkdb__msg__": true` (added to every
outbound message by the device), `type`, `list`, and `inst`. `list` and `inst` are absent from the database wide messages
(`dbStatus`, `getReport`, `task`, `pushImport`, `pushExport`).
`maxPayloadBytes` applies to every message the device sends.

Messages about a **timestamp list** also carry `"ts":true` (in `query`,
`op`, `snapshot` and `restore`). Its ops follow the timestamp list rules and
the cloud has to apply them the same way:
* `add` stores `doc` at its `_ts`, **replacing** a record that already has
  that `_ts` (a plain list would get a second record);
* `update` with no `_ts` in `doc`: every matching record **keeps its own
  `_ts`** and gets the other fields of `doc`; with a `_ts` in `doc`: the one
  matching record moves to that `_ts`, replacing a record already there;
* `delete` works as for any list.

A timestamp list's snapshot lists records in ascending `_ts` order, with
`_ts` as the first key. Plain JSON lists and compact lists look the same
to the cloud (documents as JSON); the storage form is local to the device.

Every message the device publishes carries a numeric **message id** `mid`
(unique per message, starting at a random value on each boot). The cloud
correlates its answers to it, which is what keeps late or reordered answers
from being applied to the wrong request:
* a `status` must carry the `mid` of the query it answers; only an answer
  to a query of the wait the device is currently in is acted on, and only
  once. A late answer to a query of an earlier wait (before the list was
  last in sync) is ignored;
* every `snapshot` chunk answering a `restore` must carry the `mid` of that
  `restore`; chunks of a superseded request are refused;
* an `ack` names the `mid` of the `op` (or final `snapshot` chunk) it
  acknowledges. The device maps it back to the sequence number that message
  carried (it keeps the last 8 published messages per list) and moves the
  known cloud position forward only, so acks can arrive in any order;
  unknown, repeated or older mids change nothing.

Device to cloud, on `publishTopic`:
| Message | Meaning |
|---------|---------|
| `{"__quarkdb__msg__":true,"type":"query","list":"config","inst":"a1","seq":12,"mid":101}` | What does the cloud hold for this list? `inst` is `""` for a list the device deleted. |
| `{"__quarkdb__msg__":true,"type":"op","list":"config","inst":"a1","seq":13,"mid":102,"op":"add","doc":{...}}` | One oplog entry. `op` is `add` (`doc`), `update` (`sel`, `doc`, `n`), `delete` (`sel`, `n`) or `drop` (the list was deleted; `inst` is the deleted instance). `sel` is always `{"_idx":{"$in":[4,7]}}`: the ids of the `n` changed records, never a data selector. `add` and `snapshot` documents carry their `_idx`; store it and return it unchanged. On `update` each selected record is replaced by `doc` but **keeps its own `_idx`**. |
| `{"__quarkdb__msg__":true,"type":"snapshot","list":"config","inst":"a1","seq":13,"mid":103,"i":0,"last":true,"docs":[...],"crc":3421780262,"count":7}` | Full copy in chunks of at most `maxPayloadBytes`, each with its own `mid`. Chunk `0` replaces the cloud copy; the chunk with `last` commits it at `seq` and carries the integrity check: `count` documents in total and `crc`, the CRC-32 (IEEE, same as zlib's `crc32()`) over every document in compact JSON form followed by `\n`, in order, across all chunks. |
| `{"__quarkdb__msg__":true,"type":"restore","list":"config","inst":"a1","seq":13,"mid":104}` | Please send your copy as `snapshot` chunks carrying this `mid`. |
| `{"__quarkdb__msg__":true,"type":"queryLists","mid":106}` | Which lists do you hold? Sent by the first `syncCloud()` after a boot. Answer with `cloudLists`. |
| `{"__quarkdb__msg__":true,"type":"dbStatus","mid":105,"i":0,"last":true,"storage":{...},"syncConfig":{"isSyncEnabled":true,...},"coreConfig":{...},"listConfig":[...]}` | Device status report sent every 30s by `reportStatus()` or immediately on `getReport`. `syncConfig.isSyncEnabled` reflects `isSyncEnabled()`. Chunked via `i`/`last` when exceeding `maxPayloadBytes` (`storage`/`syncConfig`/`coreConfig` on chunk `0`; `listConfig` entries across chunks without record data). |
| `{"__quarkdb__msg__":true,"type":"task","taskId":"t42","task":"pushImport","stage":"progress","bytes":2048,"total":5120,"mid":106}` | Stage of a cloud import/export task: `init`, `progress`, then `done` or `error`. See [Cloud Import/Export Tasks](#cloud-importexport-tasks). |

Cloud to device, on `subscribeTopic`:
| Message | Meaning |
|---------|---------|
| `{"__quarkdb__msg__":true,"type":"cloudLists","mid":106,"i":0,"last":true,"lists":[{"list":"config","inst":"a1","seq":12,"listType":"timestamp"}]}` | Answer to `queryLists`: every list you hold, no records. `mid` is the one of the question. Split it into chunks of at most `maxInboundBytes` (see `dbStatus`), numbered by `i` from 0, `last` only on the final one; an empty `lists` if there are none. `inst` and `seq` as in `status`; `listType` is the `type` last seen in `listConfig`, left out if the list was never reported. |
| `{"__quarkdb__msg__":true,"type":"status","list":"config","inst":"a1","seq":10,"mid":101}` | Answer to the `query` with that `mid`, acted on only while the device waits for it. `inst` `""` means the cloud has no copy. The device classifies `inst` against its current id, its history of deleted ids and the `lost` flag (table above) and sends the missing ops, a snapshot, a `restore` or a `drop`. Same instance and `seq` equal: nothing to do. |
| `{"__quarkdb__msg__":true,"type":"ack","list":"config","mid":102}` | Acknowledges the message published with that `mid` (`inst` optional, must match if present). Moves the known cloud position forward to the seq that message carried, never backwards; never triggers a resend. |
| `{"__quarkdb__msg__":true,"type":"request","list":"config","inst":"a1","from":34,"to":45}` | The cloud found a gap and asks for a range. Handled like a `status` with `seq` = `from - 1`: the device replays from `from` to its latest entry, or sends a snapshot when its oplog no longer reaches back to `from` (rolled over) or `from` is beyond what it ever issued. Throttled by `minCloudRequestIntervalMs`. |
| `{"__quarkdb__msg__":true,"type":"snapshot","list":"config","inst":"a1","seq":13,"mid":104,"i":0,"last":true,"listType":"compact","docs":[...],"crc":...,"count":...}` | Answer to `restore`, same shape as above, every chunk carrying the `mid` of the `restore`. Chunks must arrive in order starting at `0`; `inst` is read from chunk `0`. The last chunk must carry `crc` and `count` computed as above; the device compares them with what it staged and installs the copy only on a match. Documents are compacted by the device before hashing, so the cloud's wire formatting does not matter, but the documents must be the compact strings it received from the device (key order and number formatting are part of the checksum). `listType` (chunk `0`) is the type of the backed up list as last reported in `dbStatus` (`listConfig[].type`); the device restores the list as that type. |
| `{"__quarkdb__msg__":true,"type":"getReport"}` | Asks the device to immediately publish `dbStatus` (bypassing and resetting the 30-second `reportStatus()` timer). |
| `{"__quarkdb__msg__":true,"type":"pushImport","taskId":"t42","url":"https://...","user":"u","pass":"p","lists":["config"]}` | Download the archive at `url` and import it (only `lists` when given). Accepted whether or not sync is enabled. |
| `{"__quarkdb__msg__":true,"type":"pushExport","taskId":"t43","url":"https://...","user":"u","pass":"p"}` | Export (only `lists` when given) and upload to `url`. |

## Cloud Import/Export Tasks

The server can make the device import or export its database over HTTP(S).
It sends a command on the MQTT subscribe topic used for cloud sync (see
`QuarkSyncConfig`). The device then moves the archive file in chunks and
reports every stage on the publish topic. The archive is the `exportAll()` /
`importAll()` format, so a file uploaded by `pushExport` can be sent back
with `pushImport`. Tasks work whether or not any list has sync enabled.

### Setup

```cpp
#include <QuarkDB.h>
#include <QuarkMqttTransport.h>
#include <QuarkEspHttpClient.h>   // ESP8266HTTPClient / ESP32 HTTPClient

QuarkEspHttpClient http;          // TLS certificate NOT verified by default
...
// http.setCACert(ROOT_CA_PEM);   // verify the server certificate instead
quarkDB.enableSync(&transport, syncConfig);
quarkDB.enableCloudTasks(&http);  // false if http is NULL

void loop() {
  mqtt.loop();
  quarkDB.processCloudTask();     // one HTTP request per call; true while a task runs
}
```

Any other HTTP stack can be used by implementing `QuarkHttpClient`
(`src/QuarkHttpClient.h`): `getRange()` (a Range GET that writes the body to a
`Stream`) and `postChunk()` (a POST with a `Content-Range` header).

`QuarkSyncConfig` fields for tasks:

| Field | Default | Meaning |
|-------|---------|---------|
| `taskChunkBytes` | 2048 | Bytes per HTTP request (at least 64). An upload holds one chunk in RAM |
| `taskMaxBytes` | 262144 | Largest archive `pushImport` accepts |
| `taskRetries` | 3 | Retries of one chunk before the task fails with `http` |
| `taskTimeoutMs` | 600000 | Longest a task may run, including time paused while offline |
| `allowHttp` | `false` | Accept `http://` URLs as well as `https://` |

### Commands (cloud to device)

```json
{"__quarkdb__msg__":true,"type":"pushImport","taskId":"t42","url":"https://files.example.com/db.dm","user":"u","pass":"p"}
{"__quarkdb__msg__":true,"type":"pushImport","taskId":"t44","url":"https://files.example.com/db.dm","lists":["config","log"]}
{"__quarkdb__msg__":true,"type":"pushExport","taskId":"t43","url":"https://files.example.com/upload","user":"u","pass":"p"}
```

* `taskId` (up to 64 characters) is echoed in every reply.
* `url` (up to 512 characters) is required. `user` and `pass` are optional
  HTTP Basic credentials. They stay in RAM only for the length of the task
  and are never logged, published or written to flash.
* `lists` is optional:
  * Without it, `pushImport` replaces the whole database as `importAll()` does,
    and `pushExport` exports every list.
  * With it, `pushImport` adds or replaces only the named lists and keeps every
    other list, and `pushExport` puts only the named lists in the archive.
  * Every named list must exist: in the archive for an import, or on the
    device for an export.

**pushImport** downloads `url` to `/qdb_task.bin` with
`Range: bytes=<from>-<to>` requests:
* A `206` reply must carry `Content-Range`.
* A server that ignores `Range` may answer the first request with `200` and the
  whole file.
* An interrupted chunk resumes where the data stopped.

Once the file is complete, it is imported with all the checks of `importAll()`.
If the import is refused, nothing in the database changes.

**pushExport** exports to `/qdb_task.bin` and POSTs it in `taskChunkBytes`
pieces, in order. Each piece has
`Content-Type: application/octet-stream` and
`Content-Range: bytes <from>-<to>/<total>`. Any `2xx` reply accepts a chunk.
The server assembles the file from the ranges.

### Stages (device to cloud)

One `task` message is sent per stage:

```json
{"__quarkdb__msg__":true,"type":"task","taskId":"t42","task":"pushImport","stage":"init","bytes":0,"total":-1}
{"__quarkdb__msg__":true,"type":"task","taskId":"t42","task":"pushImport","stage":"progress","bytes":2048,"total":5120}
{"__quarkdb__msg__":true,"type":"task","taskId":"t42","task":"pushImport","stage":"done","bytes":5120,"total":5120,"lists":2}
{"__quarkdb__msg__":true,"type":"task","taskId":"t43","task":"pushExport","stage":"error","error":"http","http":404,"bytes":0,"total":5120}
```

`init` is sent when the command is accepted, and `progress` after every
chunk. `done` (with the number of lists imported or exported) or `error`
ends the task. Nothing follows either one, so the server can then send the
next command. Only one task runs at a time.

| `error` | Cause |
|---------|-------|
| `busy` | Another task is running. Reported for the new `taskId` only; the running task carries on |
| `badRequest` | Missing or invalid `taskId`, `url`, credentials or list names, or a URL that is not `https://` |
| `notSupported` | No HTTP client attached |
| `http` | A chunk still failed after `taskRetries`; `http` holds the last status (negative for a connection error) |
| `size` | The file is larger than `taskMaxBytes`, or its size is unknown or wrong |
| `space` | Not enough free SPIFFS space for the download |
| `storage` | The staging file could not be written or read |
| `memory` | No heap for the upload buffer |
| `import` | The downloaded archive was refused (corrupt, wrong format, missing list, list limit) |
| `export` | The export failed (for example, a named list does not exist) |
| `timeout` | The task ran longer than `taskTimeoutMs` |

Notes:
* Nothing blocks in the MQTT callback. The command only starts the task, and
  each `processCloudTask()` call does at most one HTTP request.
* While the MQTT connection is down, the task pauses (its timeout keeps
  running), so the server always receives the stages.
* `QuarkDB::init()` forgets a running task and removes its staging file.
  After a reset the device sends no `done` or `error` for that task, so the
  server needs its own timeout.
* An imported list with cloud sync enabled gets a new sequence number and a
  cleared oplog, and its next sync sends a full snapshot. The same applies to
  local `importList()` / `importAll()`.
* `getCloudTaskInfo(&doc)` fills `busy`, `step` (`idle`, `downloading`,
  `importing`, `exporting`, `uploading`), `taskId`, `task`, `bytes`, `total`
  and `httpClient`. It never includes the credentials.
* The same subset operations are available locally:
  `DBReadProcessor::exportLists(path, names)` and
  `DBWriteProcessor::importLists(path, names)`.

For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue
