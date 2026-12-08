


# QuarkDB
## NoSQL Database for Arduino Based Boards
### Use API or CLI like any DB
An [Arduino](https://arduino.cc/) library for managing data just like any other NoSQL DB.     
Data managed using ArduinoJson and SPIFFS file system for ESP boards.    
API and usage details can be found [here](/API.md)

## Features

* Create, add, find (with `$eq`, `$gt`, `$gte`, `$lt`, `$lte`, `$eleMatch` and dot paths), update and delete JSON documents in named lists
* Same operations from a sketch (API) or from the serial monitor (`QUARKDB>` command line)
* Lists stored as JSON lines, or *compact* lists stored as MessagePack
  (ArduinoJson `serializeMsgPack()`) for a smaller flash footprint, chosen per list
* Export / import a list to / from a JSON lines or compact file (`exportList`, `importList`)
* Back up and restore the whole database in one file (`exportAll`, `importAll`),
  validated with a checksum before anything is replaced
* Crash-safe rewrites and imports: a power loss never leaves a list half written
* Memory planned up front: every operation streams records through one buffer of at most
  the max record size; the imports check the free heap before loading a file or one list
  section of an archive. Limits (`setMaxRecordSize`, `setMaxRecords`, `setMaxListCount`)
  are under the sketch's control; see the prerequisites section at the top of [API.md](/API.md)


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

## More Information

More information of Quarkifi DB can be found [here](https://qstream.quarkifi.com/quarkdb/).

For any issue please reach out to xxxxxxxxxxxxxxxxxxx or raise an issue.


## License

This libary is [licensed](LICENSE) under the [MIT Licence](https://en.wikipedia.org/wiki/MIT_License).