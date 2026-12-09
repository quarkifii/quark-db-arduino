


# QuarkDB
## NoSQL Database for Arduino Based Boards
### Use API or CLI like any DB
An [Arduino](https://arduino.cc/) library for managing data just like any other NoSQL DB.     
Data managed using ArduinoJson and SPIFFS file system for ESP boards.    
API and usage details can be found [here](/API.md)

## Features

* Lists of JSON documents, stored as files on SPIFFS
* MongoDB like filters: `$eq`, `$gt`, `$gte`, `$lt`, `$lte`, `$eleMatch`, `a.b` paths
* Same operations through the API and a `QUARKDB>` command line over Serial
* Crash safe updates and deletes (a power cut never leaves a list half written)
* **Cached lists**: a list can be held in memory as JSON objects so reads
  never touch the file system and never parse anything. Writes still go to
  the file first. The number of cached lists and the bytes they may use are capped
  (defaults 2 lists / 4096 bytes) so the small heap of an ESP8266/ESP32 is
  never exhausted: a list that does not fit is simply served from the file.
  Which lists are cached is persisted on SPIFFS, so it survives a reset.
  See [Cached Lists](/API.md#cached-lists).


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

See [examples](examples) folder.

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