# QuarkDB host unit tests

Runs QuarkDB's real `src/` code on a PC (Linux / WSL / macOS) with GoogleTest.
No board, SPIFFS or Arduino core is needed: the hardware APIs are swapped for
small in-memory mocks at include time. The library code itself is unchanged.

## Running

```bash
cd test
./run_tests.sh            # build + run for both ESP8266 and ESP32 code paths
./run_tests.sh --cloud    # only the cloud backup tests (see "Cloud backup tests")
./run_tests.sh --gtest_filter='QuarkDBTest.Update*'   # any gtest flag works
./run_tests.sh --clean    # wipe the cached build first
```

The only requirement is Docker. Each run of `run_tests.sh`:

1. Builds the `quarkdb-tests` image from `docker/Dockerfile` (Ubuntu 22.04,
   CMake, g++, GoogleTest 1.15.2, ArduinoJson 7.3.0). Docker caches the image,
   so this is only slow the first time or after `docker/` changes.
2. Starts a throwaway container with the repository mounted read-only at
   `/quarkdb` and runs `docker/entrypoint.sh`, which configures, builds and
   runs both test binaries. Tests need no network access.
3. Keeps build output in the `quarkdb-test-build` Docker volume, so later runs
   are incremental and nothing is written into the repository.

### Memory checking (always on)

Every run is built and executed under **AddressSanitizer**, **LeakSanitizer**
and **UndefinedBehaviorSanitizer**. You can't switch them off. The run fails
on the first:

- out-of-bounds read or write, use-after-free, or stack-use-after-return
- memory leak not listed in `docker/lsan.supp`
- undefined behaviour, such as signed overflow, a bad shift or a misaligned
  pointer (`-fno-sanitize-recover`, so these are hard errors, not warnings)

`docker/lsan.supp` suppresses only the library's known one-time allocations:
the helpers created with `new` in `QuarkDB::init()` and in the
`DBReadProcessor`, `DBWriteProcessor`, `DBFilterProcessor`, `CommandParser`,
`ReadCommandParser` and `WriteCommandParser` constructors. These classes have no destructors. That's
harmless for a global `QuarkDB` on a device, but remove each entry once its
class frees its helpers.

The script exits non-zero if any test fails, so it can be used as-is in CI.
To use a different image or volume name, set `QUARKDB_TEST_IMAGE` or
`QUARKDB_TEST_VOLUME`.

## How the mocking works

`test/mocks` is first on the include path, so the library's own
`#include <Arduino.h>`, `<FS.h>`, `<SPIFFS.h>` and `<SPI.h>` resolve to:

| Mock | Provides |
|------|----------|
| `mocks/Arduino.h` | `String` (Arduino semantics on top of `std::string`), `Print`, `Printable`, `Stream`, `byte`, `delay`, `millis`, a `HardwareSerial Serial` double and an `EspClass ESP` double for heap statistics (`getFreeHeap`, `getMaxFreeBlockSize`, `getMaxAllocHeap`) and `random()` |
| `mocks/FS.h` | `fs::File`, `fs::Dir` and an in-memory `SPIFFS` (`exists/open/remove/openDir`, ESP32 `open("/")` + `openNextFile`) |
| `mocks/SPIFFS.h`, `mocks/SPI.h` | Thin shims so the ESP32 includes compile |
| `mocks/WString.h`, `mocks/Print.h`, `mocks/Stream.h` | Forward to `Arduino.h` for third-party headers that include the core headers directly |
| `mocks/PubSubClient.h` | In-memory double of [PubSubClient](https://github.com/knolleary/pubsubclient) 2.8 with the same public API: records publishes, enforces the real buffer-size rule, tracks subscriptions and connection state, and delivers injected messages to the callback |
| `mocks/Client.h`, `mocks/WiFiClient.h` | Inert `Client`/`WiFiClient` so `PubSubClient mqtt(wifiClient)` compiles |
| `mocks/mock_globals.cpp` | The single `Serial`, `SPIFFS` and `ESP` instances, plus `ESP.random()` / `esp_random()` for list instance ids |

ArduinoJson is built with `ARDUINOJSON_ENABLE_ARDUINO_STRING/PRINT/STREAM=1`
so it works with the mock `String`/`Print` exactly as it does on a device.

The same sources are compiled twice, as `quarkdb_tests_esp8266` (`-DESP8266`)
and `quarkdb_tests_esp32` (`-DESP32`), so both `#if` branches (for example
`getListNames()`) get tested.

### Test hooks

```cpp
SPIFFS.reset();                       // empty FS, clear fault injection
SPIFFS.writeRaw(path, "...");         // seed a list file directly
SPIFFS.readRaw(path);                 // inspect what the DB wrote
SPIFFS.failOpen("w");                 // make open(..., "w") fail ("r"/"a" too)
SPIFFS.setBeginResult(false);         // simulate a mount failure
SPIFFS.powerLossAfterOpen("w");       // cut power right after the next "w" open
SPIFFS.powerLossOnRemove(true);       // cut power mid-remove; file survives half-erased
SPIFFS.powerOn();                     // "reboot": flash keeps what was persisted
SPIFFS.rename(from, to);              // SPIFFS rules: fails if `to` exists
SPIFFS.failWriteAfter(n);             // "flash full": only n more bytes can be written
SPIFFS.unlimitedWrites();             // lift the write limit again
SPIFFS.failRename();                  // make every rename() fail (failRename(false) clears)
ESP.setFreeHeap(bytes);               // free heap the library sees (largest block = same)
ESP.setFreeHeap(bytes, largestBlock); // ... with a fragmented heap
ESP.reset();                          // back to 40000 bytes, a typical ESP8266
Serial.feed("QUARKDB>db.x.count()\n"); // drive processSerialCommand()
Serial.output();                      // everything the library printed
ESP.setMaxFreeBlock(500);             // fragmented heap: total fine, no big block
advanceMillis(ms);                    // move the mock clock (query timeout tests)

mqtt.connect("id") / mqtt.disconnect() / mqtt.setConnected(bool);   // broker connection state
mqtt.setBufferSize(n);                // publish() fails when header + topic + payload exceed it
mqtt.published();                     // every {topic, payload, retained} the device published
mqtt.subscriptions(); mqtt.isSubscribed(topic);
mqtt.failNextPublishes(n); mqtt.failSubscribe(true);   // fault injection
mqtt.deliver(topic, payload);         // hand a cloud message to the callback now
mqtt.queueIncoming(topic, payload);   // ... or on the next mqtt.loop()
```

Library layout touched by these tests: `src/utils/format_utils.h` (on-disk
formats: list files and archives, framing, table traversal),
`src/utils/memory_utils.h` (heap planning), `src/utils/db_utils.h` (list
names, paths, recovery, enumeration), `src/reader/list_reader.h`
(`DBListReader` streams a file, `DBChunkReader` reads a loaded block) and
`src/writer/list_writer.h` (`DBListWriter`, `DBHashPrint`). `exportAll` and
`importAll` are drivers over one function per phase (measure + table,
sections, trailer / table, stage sections, trailer, commit).

`unit/test_helpers.h` has the `QuarkDBTest` fixture: a fresh FS and an
initialised `QuarkDB db` for every test, plus `add()`, `update()`,
`seedPeople()`, `findNames()`, `compactHeader()`, and `frame()` helpers
(`seedPeople()` is also the data set behind the aggregate tests; its records are
listed at the top of `unit/quarkdb_aggregate_test.cpp`; `compactHeader()` / `frame()`
build the bytes of a compact list file by hand). `unit/cloud_test_helpers.h` adds
the `CloudSyncTest` fixture used by the cloud backup tests: a mocked
`PubSubClient` wired to the DB through `QuarkMqttTransport`, a
`QuarkSyncConfig` with a topic pair, and helpers to read what the device
published (`message(i)`, `types()`, `mid(i)`), to play a correlating cloud
(`cloudSends()`; `statusJson()` and `snapshotJson()` echo the `mid` of the
latest query/restore the device published for that list, `ackJson()` names
a published `mid`, `snapshotJson()` adds the `crc`/`count` of everything
sent since chunk 0 to the last chunk, with overrides for negative tests), to inspect the sync state (`inst()`,
`seq()`, `state()`, `pending()`, `oplogLines()`) and to `reboot()`.

## Layout

| File | Covers |
|------|--------|
| `unit/quarkdb_crud_test.cpp` | Public API: init, create/delete list, add, count, find (all operators, dot paths, `$eleMatch`, limits), update, delete, FS failure paths, and an end-to-end flow |
| `unit/compact_list_test.cpp` | Compact lists (`createList(name, true)`): header and frame bytes, every CRUD operation, JSON and compact lists side by side, old header-less files, corrupt and torn frames, power loss, and `db.create(name, true)` / `show lists` on the CLI |
| `unit/import_export_test.cpp` | `exportList`/`importList` in both formats, `exportAll`/`importAll` archives (table of contents, checksum, truncation, corruption, the `__QUARKDB_MAX_EXPORT_LISTS__` limit, stale rewrite files, rollback on full flash / failed rename / power loss), `removeAllLists`, and the matching CLI commands |
| `unit/memory_planning_test.cpp` | Memory planning: streaming operations handle 100 KB+ lists with a small (mocked) heap; `importList` loads the whole file and is refused up front (nothing staged) when it does not fit; `importAll` loads one list section at a time, planning for the largest section only, with contiguous byte ranges in the table; fragmented heap; empty files; 60 KB records; records above a lowered max record size are skipped but never dropped; CLI `set max_record_size` |
| `unit/list_limit_test.cpp` | `setMaxListCount` / `set max_list_count=`: default, clamping to `__QUARKDB_MAX_EXPORT_LISTS__`, enforcement on `createList`, `importList`, `importAll` and `exportAll` |
| `unit/quarkdb_aggregate_test.cpp` | Public API: `getAggregate()` (value and `double*` forms) and `getAggregateByGroup()`: every type, selectors, json paths (`a.b`, `a[0]`, `a.0`), skipped records (missing, null, non-numeric, non-scalar group key), empty/no-match lists, two decimal rounding and single precision noise, large values, group ordering and value types, every error path |
| `unit/aggregate_processor_test.cpp` | `DBAggregateProcessor` and `DBAggregateGroups` in isolation: type names, validity boundaries, `roundValue`/`isIntegral`/`formatNumber`, accumulation and grouping rules |
| `unit/filter_processor_test.cpp` | `DBFilterProcessor` matching rules in isolation, including bracket paths |
| `unit/command_parser_test.cpp` | The `QUARKDB>` serial CLI end to end: the `CommandParser` entry point dispatching to `ReadCommandParser` (find, count, exportList, exportAll, the `find(..).aggregate(..).groupBy(..)` chain) and `WriteCommandParser` (create, add, update, delete, importList, importAll), with every error message |
| `unit/command_utils_test.cpp` | `CommandUtils` text helpers in isolation: command shape checks, list name / json extraction, `findClosingParen()` with strings and nesting, quoted/bare argument splitting |
| `unit/db_utils_test.cpp` | List-name, digit, and file-path validation, `navigateJsonPath()` for every supported and malformed path form |
| `unit/load_limits_test.cpp` | Load and resource limits: 2 KB documents and 300 records of max size, the heap headroom check (`DBMemoryUtils::hasHeapRoom()`) refusing large records, fragmented heaps and aggregate groups on every scanning operation, recovery once heap is back, and the 64 character json path limit in the API and CLI |
| `unit/mock_fs_test.cpp` | Checks that the mock filesystem behaves correctly |
| `unit/power_loss_test.cpp` | Crash safety: power cut while writing `.tmp`, before or during the remove of `.jsonl` (including a half-erased file), during recovery, and mid-append, plus recovery on every operation |
| `unit/cloud_mqtt_mock_test.cpp` | Checks that the PubSubClient mock behaves like the real client where the library depends on it |
| `unit/cloud_transport_test.cpp` | `QuarkMqttTransport` over the mock, payload limit from the client buffer, MQTT topic filter matching |
| `unit/cloud_oplog_test.cpp` | Per list sync enable/disable, oplog entries for every write path (API and CLI), sequence numbers, persistence across reboots and power loss, rollover at `maxOplogBytes`, tombstones of deleted lists |
| `unit/cloud_sync_test.cpp` | The protocol: `syncCloud()` query, `status` handling (in sync, behind, no copy, ahead, instance mismatch with both restore policies), delta push in order, offline accumulation and flush, failed publish retry, acks, cloud range requests (`request` with `from`/`to`, replayed or answered with a snapshot when the oplog rolled over), waiting for the status answer with re-query after `queryTimeoutMs`, automatic restore of a wiped device on instance mismatch, the history of deleted instances (never restored, bounded, persisted) and the `lost` flag (restored or pushed as snapshot, never deltas), message-id correlation (every publish has a unique `mid`; `status` must echo the open query's, `snapshot` chunks the restore's, `ack` names the op it confirms and acks apply in any order), and the rogue-cloud defences (unsolicited status/snapshots ignored, one answer per query, request throttling, inbound size cap, restore byte cap and timeout, zero publishes for a stream of junk), and the snapshot integrity check (CRC-32 + count on the last chunk, verified against a zlib vector; wrong, missing or miscounted checksums discard the staged copy, outbound snapshots carry them too), chunked snapshots both ways, `restoreFromCloud()`, deleted lists, multiple lists, `getSyncInfo()` and an end-to-end device lifecycle |

## Cloud backup tests

`./run_tests.sh --cloud` runs only the suites named `Cloud*`
(`CloudMqttMockTest`, `CloudTransportTest`, `CloudTopicMatch`,
`CloudOplogTest`, `CloudSyncTest`), on both platforms, with the same
sanitizers. It is the same binary as the full run with
`--gtest_filter=Cloud*` applied, so an explicit `--gtest_filter` takes
precedence. The plain `./run_tests.sh` includes them.

Nothing talks to a broker: `QuarkMqttTransport` publishes into the
`PubSubClient` mock and the tests read `mqtt.published()`. The cloud is
played by the test through `cloudSends(json)`, which delivers the message
on the subscribe topic exactly like `PubSubClient::loop()` would, through
the callback registered with `setCallback()` and `QuarkDB::handleMessage()`.
The message formats are documented in `API.md` ("Cloud Backup over MQTT")
and in `src/sync/sync_manager.h`.

## Behaviour notes

- **Crash-safe rewrites.** `updateRecords()` and `deleteRecords()` write
  the new list to `/__quarkdb__/<list>.tmp`, rename it to `.new` once it is
  complete, remove the `.jsonl`, then rename `.new` to `.jsonl`. SPIFFS
  `rename()` fails if the target exists, so the remove has to come first.
  Every list operation first calls `DBUtils::recoverList()`: a `.tmp` is
  always incomplete and is discarded, and a `.new` is always complete and is
  installed. The decision never depends on whether a remove finished.
- **List names** are 1–12 characters of letters, digits, `_` or `-`. The
  longest path, `/__quarkdb__/<12 chars>.jsonl`, is 31 characters, the SPIFFS
  limit on both cores (`SPIFFS_OBJ_NAME_LEN` 32 including the NUL). The mock
  FS enforces the same 31-character limit.
- **Torn appends.** `addRecord()` adds a newline first if the file doesn't
  end with one, so a partial line left by a power cut can't swallow the next
  record. Partial lines are skipped by reads and counts, and dropped by the
  next rewrite.
- **Compact lists.** `createList(name, true)` writes a 6-byte header
  (`0xC1 "QDBC" 0x01`) and stores each record as
  `[uint16 len][MessagePack][uint16 len]` (see `src/utils/format_utils.h`).
  The format is detected from the header, so `.tmp`/`.new` recovery and the
  list name rules are unchanged. Reads stop at an incomplete frame; a frame
  with a valid length but unreadable payload is skipped like a corrupt JSON
  line. `addRecord()` checks in O(1) that the last frame is complete and, if
  not, rewrites the list without it before appending, so a torn frame can
  never misalign later records.
- **Memory planning.** Only `importList` and `importAll` load data into
  memory, and only they are gated by `DBMemoryUtils::hasHeapFor()`
  (`src/utils/memory_utils.h`: block + 2 × `maxRecordSize` + 8 KB of free
  heap, and one free block for the block, read from the `ESP` object).
  `importList` loads the whole file; `importAll` reads the archive's table
  of contents, allocates one block for the largest list section and loads
  one section at a time, re-reading table entries from the file instead of
  keeping them, so its memory does not grow with the number of lists (capped
  at `maxListCount`, itself capped at `__QUARKDB_MAX_EXPORT_LISTS__`). Both parse the loaded bytes with
  `DBChunkReader` (`src/reader/list_reader.h`). Every other operation
  streams records through one fixed buffer of `min(file size,
  maxRecordSize)` bytes (`DBListReader`) and is not gated. Nothing grows a buffer while reading or
  relies on `malloc()` returning `NULL` (on a board it crashes instead). A
  frame longer than the buffer is read through and skipped, and any
  operation that would have to drop it (rewrite, export, import) fails
  instead. Compact appends reject records larger than `maxRecordSize`, and
  the CLI's `set max_record_size=` reaches the processors.
- **Import / export.** `exportList` and `exportAll` write straight to the
  target path (it is overwritten) and remove it again if a write fails.
  `importList` and `importAll` stage everything into `.tmp` files, validate
  strictly (every record must parse and be an object; archives must end with
  a matching record count and FNV-1a checksum) and only then rename to
  `.new` and install, so a failure leaves the existing lists untouched and a
  power loss during the install is rolled forward by `recoverList()`.
  Paths get a leading `/`, must be at most 31 characters, and exports are
  refused inside `/__quarkdb__/`.
- **Error codes.** `getRecords()`, `getRecordCount()`, `updateRecords()` and
  `deleteRecords()` all return `-1` for a missing or invalid list, a bad
  selector, or a filesystem error.
- **TBD stubs.** `removeRecords()` returns `false` and `getDBStat()`
  returns `nullptr` until they're implemented. The processor
  `setMaxRecords()` stores the value but doesn't enforce it yet, and
  `setMaxRecordSize()` is enforced for compact lists only. The test build
  doesn't use `--gc-sections`, so any declared-but-undefined method that
  gets called fails the build.
- **Update replaces.** `updateRecords()` replaces the whole document instead
  of merging fields. The tests treat this as intended behaviour.
- **Sync files.** A synced list has `/__quarkdb__/<list>.sync` (instance
  id, sequence counter, options) and `/__quarkdb__/<list>.oplog` next to its
  `.jsonl`; a restore stages the cloud copy in `<list>.rst` and installs it
  through `.new`. None of them show up in `show lists`. The sequence
  counter in `.sync` is only a lower bound (refreshed every 32 changes); the
  newest oplog line carries the real value and is reconciled on load, so
  the counter never goes backwards. `deleteList()` on a
  synced list leaves a tombstone `.sync` (no instance id, the deleted one
  appended to `hist`) until the cloud has been told; `createList()` while
  an instance is live sets `lost`.
- **Sync is observable, not blocking.** Every publish goes through
  `QuarkTransport::publish()` synchronously, so after a write or a delivered
  cloud message the tests can assert on `mqtt.published()` right away.
  Nothing waits for the broker: `restoreFromCloud()` only sends the request
  and the list changes when the last snapshot chunk is handled.
- **Aggregates.** `getAggregate()` streams the list once (JSON or compact) and
  never builds the result array, so it is not limited by `setMaxRecords()`. Every value is
  rounded to two decimals (`DBAggregateProcessor::roundValue()`), which also
  removes the single precision noise float records produce when summed
  (`126.0000019` becomes `126`). The value form returns `-1` both for errors
  and for `MAX`, `MIN` and `AVG` with nothing to aggregate; the `double*` form
  returns the number of contributing records instead, so `0` and `-1` are
  distinguishable. `getAggregateByGroup()` keys groups by the group element's
  json text (`"true"`, `"2.5"`), keeps first-seen order and stores whole
  numbers as integers. ArduinoJson may keep numbers as `float`, so the tests
  compare aggregate values with a `0.01` tolerance (`EXPECT_VALUE`) rather
  than exactly; only values taken straight from the `double*` API, which are
  exact two decimal doubles, are compared with `EXPECT_DOUBLE_EQ`. `DBAggregateGroups` is a small linked list freed by its destructor,
  so it needs no `lsan.supp` entry; the `DBAggregateProcessor` created in the
  `DBReadProcessor` constructor is covered by the existing entry.
- **Heap headroom.** Every list scan (`getRecords`, `getRecordCount`,
  `updateRecords`, `deleteRecords`, `exportList`, `exportAll`, the aggregates)
  streams through `DBListReader`, which calls `DBMemoryUtils::hasRoomForRecord()`
  before parsing a record, and `DBAggregateGroups::add()` calls
  `DBMemoryUtils::hasHeapRoom()` before creating a group (`src/utils/memory_utils.cpp`).
  Both read the mocked `ESP` heap figures and refuse (return `-1`,
  print `ERROR: Not enough free memory ...`) when less than
  `__QUARKDB_MIN_FREE_HEAP__` (4096) would remain or no free block is large
  enough. The `QuarkDBTest` fixture resets `ESP` to 40000 bytes free, so the
  checks pass unless a test lowers the heap on purpose. On a host build
  without `ESP8266`/`ESP32` defined `hasHeapRoom()` always returns true.
- **Json paths.** `DBUtils::navigateJsonPath()` is shared by filters and
  aggregates. Aggregate and group by paths are limited to
  `__QUARKDB_MAX_JSON_PATH_LEN__` (64) characters. Malformed paths (`a..b`, `.a`, `a.`, `a[`, `a[x]`, `a[-1]`) and
  indexes longer than 9 digits match nothing instead of erroring.
- **Not fixed yet:** the classes never free the helpers they create with
  `new` (see `docker/lsan.supp`).
- **Source layout.** `src/command/command_parser.cpp` is only the `QUARKDB>`
  entry point: it recognises the command and hands it to
  `command/reader/read_parser.cpp` (find, count, exportList, exportAll, aggregates) or
  `command/writer/write_parser.cpp` (create, add, update, delete, importList, importAll), with the
  text helpers both need in `command/command_utils.cpp`. Likewise
  `utils/db_utils.cpp` holds names, files and json paths while
  `utils/memory_utils.cpp` holds heap planning, headroom, and input size limits.
