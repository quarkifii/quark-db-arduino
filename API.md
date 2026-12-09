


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
#### Command Line using Serial Monitor
```  
cmd# QUARKDB>db.create("testMyList")
out# Successfully created ->testMyList  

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
#### Using API
```arduino 
quarkDB.setMaxRecords(600);  
``` 
#### Command Line using Serial Monitor
```  
QUARKDB>set max_records=600  
```

## Cached Lists
By default every read of a list scans its file on SPIFFS. A list can instead be
marked as a *cached list*: its records are loaded into memory on the first
read/write after it is enabled and every `getRecords()`/`getRecordCount()` is
then answered from memory without touching the file system. Writes
(`addRecord()`, `updateRecords()`, `deleteRecords()`) still go to the file
first, so nothing is lost on a reset, and the memory copy is kept in step
afterwards.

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
  limit, `addRecord()` still succeeds and the record is on file, but the
  list drops out of memory and turns into a file stored list. Nothing of it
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
  set them in `setup()`. `disableCachedList()` and `deleteList()` remove
  the marker.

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
| `bool enableCachedList(String listName)` | `false` if the list does not exist (or the marker file could not be written) | `db.enableCache("list")` | Enables (and persists) the cache of a list; loads it if it fits |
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

Call it after `createList()`. Returns `false` if the list does not exist (or
the marker file could not be written). Returns `true` even when the list does
not fit in the cache limits yet; use `isListCached()` to know whether it is
really held in memory. The setting survives a reset, so calling it again on
an already enabled list is harmless.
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
list exist, whether or not the list has been loaded since the reset. Nothing
is loaded by this call. `false` for a missing list.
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
For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue
