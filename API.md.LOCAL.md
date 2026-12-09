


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
Compact lists are marked with `[compact]`
```  
cmd# QUARKDB>show lists
out# Lists found are..
sensors
testMyList [compact]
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
  list count.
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
Writes every list, with its records and whether it is compact, into a single
archive file in a compact form unique to QuarkDB (records are stored as
MessagePack; the archive ends with a record count and a checksum, see
[Storage formats](#storage-formats)). The same file name rules as for
`exportList` apply; an existing file is overwritten and a partial file is
removed on failure. Corrupt or incomplete records in a list are skipped.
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
archive is recreated in its original form (JSON or compact) with its records,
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
  access, as after an interrupted update.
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
  [uint8 nameLength][12 bytes name, zero padded][uint8 flags]   flags bit 0 = compact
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

For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue
