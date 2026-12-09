


# QuarkDB
## NoSQL Database for Arduino Based Boards
### Use API or CLI like any DB
An [Arduino](https://arduino.cc/) library for managing data just like any other NoSQL DB.     
Data managed using ArduinoJson and SPIFFS file system for ESP boards.    
API and usage details can be found [here](/API.md)

## Features

* Create and delete lists (collections) of json documents on SPIFFS
* Add, find, update and delete documents with MongoDB style selectors
  (`$eq`, `$gt`, `$gte`, `$lt`, `$lte`, `$eleMatch`) and json paths into
  nested objects and arrays (`person.age`, `scores[0]`, `a[0].b[5].c.f`)
* Aggregate functions `MAX`, `MIN`, `SUM`, `AVG` and `COUNT` over the matching
  documents, optionally grouped by another element
* The same operations from the serial monitor with a `QUARKDB>` command line
* Heap headroom checks before every record parse and group allocation, so a
  list too big for the remaining memory ends in an error instead of a reboot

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
* `aggregate-data`: MAX, MIN, SUM, AVG and COUNT through the API
* `aggregate-data-groupby`: the same aggregates grouped by an element
* `commandline`: every `QUARKDB>` command for the serial monitor, including the aggregate and group by chains

## Tests

Host unit tests (no board needed) live in the [test](test) folder, see
[test/README.md](test/README.md).

## More Information

More information of Quarkifi DB can be found [here](https://qstream.quarkifi.com/quarkdb/).

For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue.


## License

This libary is [licensed](LICENSE) under the [MIT Licence](https://en.wikipedia.org/wiki/MIT_License).