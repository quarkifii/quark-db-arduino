


# QuarkDB
## NoSQL Database for Arduino Based Boards
### Use API or CLI like any DB
An [Arduino](https://arduino.cc/) library for managing data just like any other NoSQL DB.     
Data managed using ArduinoJson and SPIFFS file system for ESP boards.    
API and usage details can be found [here](/API.md)

## Features

* Create, add, find (with `$eq`, `$gt`, `$gte`, `$lt`, `$lte`, `$eleMatch` and json paths into nested objects and arrays such as `person.age`, `scores[0]`, `a[0].b[5].c.f`), update and delete JSON documents in named lists
* Aggregate functions `MAX`, `MIN`, `SUM`, `AVG` and `COUNT` over the matching documents, optionally grouped by another element (`getAggregate`, `getAggregateByGroup`, `.aggregate(..).groupBy(..)`)
* **Timestamp series lists** for IoT data: `createTimedList("temps")` keeps records sorted and unique by their `_ts` (epoch milliseconds) key, with time range queries in ascending or descending order (`find({}).range(start, end, -1)`). See [Timestamp Series Lists](/API.md#timestamp-series-lists)
* **Cached lists**: a plain JSON list can be held in memory as JSON objects so `getRecords`/`getRecordCount` never touch the file system and never parse anything. Writes (`addRecord`, `addRecords`, `updateRecords`, `deleteRecords`) still go to the file first and update memory afterwards. The number of cached lists and the bytes they may use are capped (defaults 2 lists / 4096 bytes) so the small heap of an ESP8266/ESP32 is never exhausted: a list that does not fit is simply served from the file. Which lists are cached is persisted on SPIFFS, so it survives a reset. See [Cached Lists](/API.md#cached-lists).
* Same operations from a sketch (API) or from the serial monitor (`QUARKDB>` command line)
* Lists stored as JSON lines, or *compact* lists stored as MessagePack
  (ArduinoJson `serializeMsgPack()`) for a smaller flash footprint, chosen per list (`createList("compact", true)`)
* Export / import a list to / from a JSON lines or compact file (`exportList`, `importList`)
* Back up and restore the whole database in one file (`exportAll`, `importAll`),
  validated with a checksum before anything is replaced
* Cloud backup over MQTT (`QuarkMqttTransport.h` / `QuarkTransport.h`) with a per-list oplog for offline changes and on-demand or automatic restore
* Server driven import/export of the whole DB or some lists over HTTPS (`pushImport` / `pushExport`, `QuarkEspHttpClient.h`)
* Crash-safe rewrites and imports: a power loss never leaves a list half written
* Heap headroom and memory planning checks: per-record and per-group heap headroom checks keep scans and aggregates from exhausting memory, while `importList` / `importAll` check free heap before loading data into memory. Limits (`setMaxRecordSize`, `setMaxRecords`, `setMaxListCount`) are under the sketch's control; see the prerequisites section at the top of [API.md](/API.md)

```arduino
JsonDocument results;
// Documents with age greater than 22
int count = quarkDB.getRecords("testMyList", "{\"age\" : { \"$gt\" : 22 } }", &results);
// Largest age among them (aggregate values are rounded to two decimals)
double oldest = quarkDB.getAggregate("testMyList", "{\"age\" : { \"$gt\" : 22 } }", "age", MAX);
// Largest age per location, e.g. {"del":23,"blr":43}
int groups = quarkDB.getAggregateByGroup("testMyList", "{\"age\" : { \"$gt\" : 22 } }", "age", "location", MAX, &results);
```
```
QUARKDB>db.testMyList.find({"age" : {"$gt" : 22 }})
QUARKDB>db.testMyList.find({"age" : {"$gt" : 22 }}).aggregate("MAX" , "age")
QUARKDB>db.testMyList.find({"age" : {"$gt" : 22 }}).aggregate("MAX" , "age").groupBy("location")
```

### Cloud backup over MQTT
Lists can be backed up to the cloud through an MQTT topic pair. The device
stays the master copy: every change is logged to a per list oplog and
published as a delta when connected, accumulated on flash while offline and
sent as a snapshot when the oplog rolled over. A list can be restored from
the cloud copy on demand or automatically after a flash wipe. Works with
[PubSubClient](https://github.com/knolleary/pubsubclient) out of the box
(`QuarkMqttTransport.h`) or any client behind the `QuarkTransport`
interface (`QuarkTransport.h`). See [Cloud Backup over MQTT](/API.md#cloud-backup-over-mqtt) and
[examples/cloud-sync](examples/cloud-sync).

### Cloud import/export over HTTPS
The server can send `pushImport` (download an archive from a URL in Range
chunks and import it) or `pushExport` (export and upload it in
Content-Range chunks) over MQTT, for the whole DB or a list subset, with
HTTP Basic credentials. The device reports `init`, `progress`, then `done`
or `error`. See [Cloud Import/Export Tasks](/API.md#cloud-importexport-tasks)
and [examples/cloud-import-export](examples/cloud-import-export).


## Compatible Hardware

* ESP8266 based boards
* ESP32 based boards    
  *NOTE:* Other boards will be supported soon.

## Installation

### Using the Arduino IDE Library Manager

1. Choose `Sketch` -> `Include Library` -> `Manage Libraries...`
2. Type `QuarkDB` into the search box.
3. Click the row to select the library.
4. Click the `Install` button to install the library.

### Using Git
``` 
cd ~/Documents/Arduino/libraries/ 
git clone https://github.com/quarkifii/quark-db-arduino QuarkDB 
``` 
## API and CLI

See [API and CLI commands](/API.md).

## Examples

See [examples](examples) folder:

* `basic-api`, `basic-filter-data`, `advanced-filter-data`: create, add, find, update and delete through the API
* `compact-api`: compact lists (`createList(name, true)`)
* `export-data`, `import-data`: exporting and importing lists and archives
* `cloud-sync`: cloud backup over MQTT
* `cloud-import-export`: server driven import/export over HTTPS (`pushImport` / `pushExport`)
* `aggregate-data`: MAX, MIN, SUM, AVG and COUNT through the API
* `aggregate-data-groupby`: the same aggregates grouped by an element
* `timestamp-series-write`, `timestamp-series-read`, `timestamp-series-commandline`: timestamp series lists (`createTimedList(name)`): write and read APIs, and the same over the prompt
* `commandline`: every `QUARKDB>` command for the serial monitor, including the aggregate and group by chains

## Tests

Host unit tests (no board needed) live in [test](test); `./run_tests.sh`
runs everything and `./run_tests.sh --cloud` runs the cloud backup and cloud task tests. See
[test/README.md](test/README.md).

| Example | Shows |
|---------|-------|
| [basic-api](examples/basic-api) | Create a list, add, count, find, update, delete records through the API |
| [basic-filter-data](examples/basic-filter-data) | Equality and comparison filters |
| [advanced-filter-data](examples/advanced-filter-data) | Nested documents, arrays and `$eleMatch` |
| [cached-list](examples/cached-list) | Cached lists: enable/disable, memory limits, falling back to the file |
| [commandline](examples/commandline) | The `QUARKDB>` command line over the Serial Monitor |

## More Information

More information of Quarkifi DB can be found [here](https://qstream.quarkifi.com/quarkdb/).

For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue.


## License

This libary is [licensed](LICENSE) under the [MIT Licence](https://en.wikipedia.org/wiki/MIT_License).