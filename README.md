


# QuarkDB
## NoSQL Database for Arduino Based Boards
### Use API or CLI like any DB
An [Arduino](https://arduino.cc/) library for managing data just like any other NoSQL DB.     
Data managed using ArduinoJson and SPIFFS file system for ESP boards.    
API and usage details can be found [here](/API.md)

### Features
* Create/delete lists (collections) of JSON documents, add/find/update/delete records with MongoDB style selectors (`$eq`, `$gt`, `$lt`, `$gte`, `$lte`, `$eleMatch`)
* Same operations through a `QUARKDB>` command line over the serial monitor
* **Timestamp series lists** for IoT data: `createList("temps", true)` keeps records sorted and unique by their `_ts` (epoch milliseconds) key, with time range queries in ascending or descending order (`find({}).range(start, end, -1)`). See [Timestamp Series Lists](/API.md#timestamp-series-lists)
* Crash safe writes: a power loss during an update, delete or insert never corrupts a list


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

* `basic-api`, `basic-filter-data`, `advanced-filter-data` – lists, filters and the API
* `commandline` – the `QUARKDB>` serial prompt
* `timestamp-series-write`, `timestamp-series-read`, `timestamp-series-commandline` – timestamp series lists: write and read APIs, and the same over the prompt

## More Information

More information of Quarkifi DB can be found [here](https://qstream.quarkifi.com/quarkdb/).

For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue.


## License

This libary is [licensed](LICENSE) under the [MIT Licence](https://en.wikipedia.org/wiki/MIT_License).