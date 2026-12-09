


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
(`__QUARKDB_MAX_PATH_LEN__`); longer ones are rejected with an error.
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
  is a json path of at most 64 characters (`__QUARKDB_MAX_PATH_LEN__`). A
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
  (`__QUARKDB_MAX_PATH_LEN__`):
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
Aggregate / group by json path    1 to 64 characters   (__QUARKDB_MAX_PATH_LEN__)
Array index in a json path        up to 9 digits       (__QUARKDB_MAX_INDEX_DIGITS__)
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
For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue
