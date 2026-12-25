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

`./run_cloud_tests.sh` runs the cloud scenarios against a real server, see
[Live cloud tests](#live-cloud-tests).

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

`docker/lsan.supp` is currently empty: `QuarkDB`, `DBReadProcessor`,
`DBWriteProcessor`, `DBFilterProcessor`, `CommandParser`,
`ReadCommandParser`, `WriteCommandParser`, `DBSyncManager`, and
`DBCacheManager` all have destructors that free the helpers they create, and
`QuarkDB::init()` frees the previous helpers when it is called again. Add an
entry there only for an allocation that is deliberately never freed.

The script exits non-zero if any test fails, so it can be used as-is in CI.
To use a different image or volume name, set `QUARKDB_TEST_IMAGE` or
`QUARKDB_TEST_VOLUME`.

## How the mocking works

`test/mocks` is first on the include path, so the library's own
`#include <Arduino.h>`, `<FS.h>`, `<SPIFFS.h>` and `<SPI.h>` resolve to:

| Mock | Provides |
|------|----------|
| `mocks/Arduino.h` | `String` (Arduino semantics on top of `std::string`), `Print`, `Printable`, `Stream`, `byte`, `delay`, `millis`, a `HardwareSerial Serial` double and an `EspClass ESP` double for heap statistics (`getFreeHeap`, `getMaxFreeBlockSize`, `getMaxAllocHeap`) and `random()` |
| `mocks/FS.h` | `fs::File` (`read/write/seek/position/size`), `fs::Dir` and an in-memory `SPIFFS` (`exists/open/remove/rename/openDir`, ESP32 `open("/")` + `openNextFile`) |
| `mocks/SPIFFS.h`, `mocks/SPI.h` | Thin shims so the ESP32 includes compile |
| `mocks/WString.h`, `mocks/Print.h`, `mocks/Stream.h` | Forward to `Arduino.h` for third-party headers that include the core headers directly |
| `mocks/PubSubClient.h` | In-memory double of [PubSubClient](https://github.com/knolleary/pubsubclient) 2.8 with the same public API: records publishes, enforces the real buffer-size rule, tracks subscriptions and connection state, and delivers injected messages to the callback |
| `mocks/MockHttpClient.h` | In-memory HTTP server behind the library's `QuarkHttpClient` interface (what `QuarkEspHttpClient` does on a device): serves files with `Range` (206 + `Content-Range`, 416 past the end, 404 unknown), Basic auth (401), assembles `Content-Range` POST chunks, records every request, and injects faults (failing statuses, ignored `Range`, missing length/total, wrong total, shifted range, dropped connection) |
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
SPIFFS.bytesRead(path);               // bytes read from a file since reset()/resetStats()
SPIFFS.resetStats();                  // zero the read counters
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

http.serve(url, bytes);               // MockHttpClient: a file the device can download
http.requireAuth(user, pass);         // 401 unless Basic credentials match
http.failNext(n, status);             // next n requests answer status (negative = connection error)
http.ignoreRange(); http.omitLength(); http.hideTotal(); http.lieAboutTotal(n);
http.shiftRange(); http.dropAfter(bytes); http.setUploadStatus(status);
http.requests(); http.requestCount("GET");   // what the device asked for
http.uploaded(url); http.uploadTotal(url);    // the file assembled from POST chunks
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
`seedPeople()`, `findNames()`, `compactHeader()`, `frame()`, and `tsMarkerPath()` / `tsState()` helpers
(`seedPeople()` is also the data set behind the aggregate tests; its records are
listed at the top of `unit/quarkdb_aggregate_test.cpp`; `compactHeader()` / `frame()`
build the bytes of a compact list file by hand, and `tsMarkerPath()` / `tsState()`
build the `.ts` marker path and cached state). `unit/cloud_test_helpers.h` adds
the `CloudSyncTest` fixture used by the cloud backup tests: a mocked
`PubSubClient` wired to the DB through `QuarkMqttTransport`, a
`QuarkSyncConfig` with a topic pair, and helpers to read what the device
published (`message(i)`, `types()`, `mid(i)`), to play a correlating cloud
(`cloudSends()`; `statusJson()` and `snapshotJson()` echo the `mid` of the
latest query/restore the device published for that list, `ackJson()` names
a published `mid`, `snapshotJson()` adds the `crc`/`count` of everything
sent since chunk 0 to the last chunk, with overrides for negative tests), to inspect the sync state (`inst()`,
`seq()`, `state()`, `pending()`, `oplogLines()`) and to `reboot()`.

## Library layout (what the tests exercise)

| Class | Role |
|-------|------|
| `DBReadProcessor` / `DBWriteProcessor` | Facades used by `QuarkDB` and the CLI. Validate the list name, recover an interrupted rewrite, check the list exists, then dispatch to the format-aware streaming reader/writer (plain JSON and compact MessagePack) or to `DBTimestampListReader` / `DBTimestampListWriter` for timestamp lists. `DBWriteProcessor` also owns list lifecycle (`createList`/`createTimedList`/`deleteList`, `.ts` marker file). |
| `DBBaseListReader` (abstract) | Common line-oriented reading for timestamp lists: `nextRecordLine()`, `matches()`, `countRecords()`, result array building. |
| `DBTimestampListReader` | A record needs a valid `_ts` plus another field; `_ts` order, `getRecordsInRange()`, `countRecords()` from the cached state when it matches the file |
| `DBBaseListWriter` (abstract) | Common line-oriented writing for timestamp lists: `appendLines()`, the crash-safe `beginRewrite()`/`commitRewrite()` pair, `rewriteMatches()` (drop or replace matches), `countMatches()`, `allowedNewRecords()`. |
| `DBTimestampListWriter` | `_ts` validation and `_ts`-first serialisation, sort + merge insert with capacity, keep-`_ts` and move-`_ts` updates, the cached list state in the marker |

A handy trick used by the cached list tests: `SPIFFS.failOpen("r")` after
enabling a cache proves that an answer came from memory, since a file based
read would return `-1`.

## Layout

| File | Covers |
|------|--------|
| `unit/quarkdb_crud_test.cpp` | Public API: init, create/delete list, add, count, find (all operators, dot paths, `$eleMatch`, limits), update, delete, FS failure paths, and an end-to-end flow |
| `unit/compact_list_test.cpp` | Compact lists (`createList(name, true)`): header and frame bytes, every CRUD operation, JSON and compact lists side by side, old header-less files, corrupt and torn frames, power loss, and `db.create(name, true)` / `show lists` on the CLI |
| `unit/timestamp_list_test.cpp` | Timestamp lists: `createTimedList(name)` and the marker file, `_ts` validation (every invalid format, 0 and 2^53-1 boundaries), sorted storage with `_ts` first, replacement on equal `_ts`, ordered reads, exclusive time ranges (ascending/descending, limits, empty/reversed/open intervals, >255 records), the three update modes (keep `_ts`, move single match, refuse several matches), refusal of `_ts`-only records on add/batch/update and of `_ts`-only stored lines, the cached state in the marker (content after each operation, appends reading at most one byte, rebuild after torn/edited files and empty/corrupt/old-version markers), max records on single/batch adds (replacements vs new records, lowered limits, zero), batch `addRecords()`, a randomised model check of the sorted-unique-bounded invariant, and a logging scenario |
| `unit/import_export_test.cpp` | `exportList`/`importList` in both formats, `exportAll`/`importAll` archives (table of contents, checksum, truncation, corruption, the `__QUARKDB_MAX_EXPORT_LISTS__` limit, stale rewrite files, rollback on full flash / failed rename / power loss), subset archives with `exportLists`/`importLists` (order, missing/duplicate names, whole-archive checksum, list limit counting new lists only, power loss), `removeAllLists`, and the matching CLI commands |
| `unit/memory_planning_test.cpp` | Memory planning: streaming operations handle 100 KB+ lists with a small (mocked) heap; `importList` loads the whole file and is refused up front (nothing staged) when it does not fit; `importAll` loads one list section at a time, planning for the largest section only, with contiguous byte ranges in the table; fragmented heap; empty files; 60 KB records; records above a lowered max record size are skipped but never dropped; CLI `set max_record_size` |
| `unit/list_limit_test.cpp` | `setMaxListCount` / `set max_list_count=`: default, clamping to `__QUARKDB_MAX_EXPORT_LISTS__`, enforcement on `createList`, `createTimedList`, `importList`, `importAll` and `exportAll` |
| `unit/quarkdb_aggregate_test.cpp` | Public API: `getAggregate()` (value and `double*` forms) and `getAggregateByGroup()`: every type, selectors, json paths (`a.b`, `a[0]`, `a.0`), skipped records (missing, null, non-numeric, non-scalar group key), empty/no-match lists, two decimal rounding and single precision noise, large values, group ordering and value types, every error path |
| `unit/aggregate_processor_test.cpp` | `DBAggregateProcessor` and `DBAggregateGroups` in isolation: type names, validity boundaries, `roundValue`/`isIntegral`/`formatNumber`, accumulation and grouping rules |
| `unit/filter_processor_test.cpp` | `DBFilterProcessor` matching rules in isolation, including bracket paths and exact comparison of epoch millisecond values |
| `unit/command_parser_test.cpp` | The `QUARKDB>` serial CLI end to end: the `CommandParser` entry point dispatching to `ReadCommandParser` (find, count, exportList, exportAll, `find(..).range(..)` and `find(..).aggregate(..).groupBy(..)` chains) and `WriteCommandParser` (create, createTimedList, add, array `add([...])`, update, delete, importList, importAll), `show lists` marking `[compact]` / `[timestamp]`, plus `db.enableCache`, `db.disableCache`, `db.setMaxCachedList`, `db.setMaxCacheRecordsSize` and `show cache`, with every error message |
| `unit/command_utils_test.cpp` | `CommandUtils` text helpers in isolation: command shape checks, list name / json extraction, `findClosingParen()` with strings and nesting, quoted/bare argument splitting |
| `unit/cached_list_test.cpp` | Cached lists: enable/disable, reads served from memory, writes kept in step with the file, in-memory filtering giving the same results as file reads for every filter, the list/size limits (clamping, falling back to the file, coming back when the list fits), persistence of the enabled state across `init()` via the `.cache` marker files, and failure/power-loss paths |
| `unit/db_utils_test.cpp` | List-name, digit, and file-path validation, `navigateJsonPath()`, `_ts` validation, fast line timestamp parser, `_ts`-first serialisation, CLI timestamp text parsing |
| `unit/memory_utils_test.cpp` | `DBMemoryUtils`: heap planning, headroom, input size limits, cache limit clamping, record byte budget, list slots and cache free heap headroom |
| `unit/load_limits_test.cpp` | Load and resource limits: 2 KB documents and 300 records of max size, the heap headroom check (`DBMemoryUtils::hasHeapRoom()`) refusing large records, fragmented heaps and aggregate groups on every scanning operation, recovery once heap is back, and the 64 character json path limit in the API and CLI |
| `unit/mock_fs_test.cpp` | Checks that the mock filesystem behaves correctly |
| `unit/power_loss_test.cpp` | Crash safety: power cut while writing `.tmp`, before or during the remove of `.jsonl` (including a half-erased file), during recovery, and mid-append, plus recovery on every operation; the same for timestamp list inserts/updates, for the marker file during create/delete, and for the cached state around an append and a rewrite install |
| `unit/cloud_list_types_test.cpp` | Cloud backup of every list form. For JSON, compact and timestamp lists alike (`CloudListTypesSync`, one run per form): every write path (API add, batch, update, delete and the CLI) logged with consecutive seqs offline, pushed right away online, replayed in order after a reconnect, a rolled over oplog covered by a complete snapshot, a cloud range request replayed from the oplog, and a deleted list sent as a `drop`. Also: oplog entries of timestamp lists (out of order adds, replacements, both update modes, batches, refused and skipped records not logged), offline replay, the `"ts":true` flag on timestamp list messages only, timestamp snapshots sorted with `_ts` first, compact snapshots carrying every record as JSON and chunked like plain ones, no snapshot commit when the heap runs out, a flash wipe + automatic restore round trip byte for byte for JSON, compact and timestamp lists, restore keeping the local form (compact stays compact, `_ts` first), refusal of timestamp snapshots that are unsorted (also across chunks), duplicate, missing/invalid `_ts` or `_ts`-only, max records on restore, stale timestamp state after restore, power loss while installing, and an imported timestamp list sent as a flagged snapshot |
| `unit/cloud_http_mock_test.cpp` | Checks that the HTTP client mock honours the `QuarkHttpClient` contract (Range replies, totals, 404/416, auth, fault injection, short writes to a full flash, chunk assembly) |
| `unit/cloud_task_test.cpp` | Cloud tasks `pushImport` / `pushExport`: stage sequence (init, progress, done or terminal error), full and subset import/export byte for byte, chunking, retries, dropped connections resumed, servers without Range, size/space/storage limits, archive corruption inside and outside the subset, busy, bad requests, URL prefix and https rules, no HTTP client, timeout, pause while offline, one HTTP request per `processCloudTask()`, credentials never published or logged, and the snapshot of an imported synced list |
| `unit/cloud_mqtt_mock_test.cpp` | Checks that the PubSubClient mock behaves like the real client where the library depends on it |
| `unit/cloud_transport_test.cpp` | `QuarkMqttTransport` over the mock, payload limit from the client buffer, MQTT topic filter matching |
| `unit/cloud_query_lists_test.cpp` | `queryLists` after a boot: lists only the cloud has restored in every form, deleted / switched off / unsynced ones left out, lists created before the answer, limits, chunks, retries, interrupted restores, power loss at every step |
| `unit/cloud_row_id_test.cpp` | Record ids (`_idx`) for every list form: updates and deletes sent by id only, ids never reused across deletes and reboots, hidden from reads and exports, records without id (older data, imports, old cloud copies) numbered and sent as a snapshot, restores and their replay |
| `unit/cloud_oplog_test.cpp` | Per list sync enable/disable, oplog entries for every write path (API and CLI), sequence numbers, persistence across reboots and power loss, rollover at `maxOplogBytes`, tombstones of deleted lists |
| `unit/cloud_sync_test.cpp` | The protocol: `syncCloud()` query, `status` handling (in sync, behind, no copy, ahead, instance mismatch with both restore policies), delta push in order, offline accumulation and flush, failed publish retry, acks, cloud range requests (`request` with `from`/`to`, replayed or answered with a snapshot when the oplog rolled over), waiting for the status answer with re-query after `queryTimeoutMs`, automatic restore of a wiped device on instance mismatch, the history of deleted instances (never restored, bounded, persisted) and the `lost` flag (restored or pushed as snapshot, never deltas), message-id correlation (every publish has a unique `mid`; `status` must echo the open query's, `snapshot` chunks the restore's, `ack` names the op it confirms and acks apply in any order), and the rogue-cloud defences (unsolicited status/snapshots ignored, one answer per query, request throttling, inbound size cap, restore byte cap and timeout, zero publishes for a stream of junk), and the snapshot integrity check (CRC-32 + count on the last chunk, verified against a zlib vector; wrong, missing or miscounted checksums discard the staged copy, outbound snapshots carry them too), chunked snapshots both ways, `restoreFromCloud()`, deleted lists, multiple lists, `getSyncInfo()` and an end-to-end device lifecycle |

## Cloud backup tests

`./run_tests.sh --cloud` runs only the suites named `Cloud*`
(`CloudMqttMockTest`, `CloudTransportTest`, `CloudTopicMatch`,
`CloudOplogTest`, `CloudSyncTest`, `CloudListTypesTest`, `CloudListTypesRoundTrip`, `CloudListTypesSync`, `CloudHttpMockTest`, `CloudTaskTest`), on both platforms, with the same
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

## Live cloud tests

`run_cloud_tests.sh` runs the cloud backup scenarios against a **real cloud
server** instead of a scripted one:

```bash
./run_cloud_tests.sh <cloudip> <cloud port> <mqtt username> <mqtt password> <upstream topic> <downstream topic>
./run_cloud_tests.sh 192.168.1.20 1883 dev1 secret devices/dev1/quarkdb/out devices/dev1/quarkdb/in
./run_cloud_tests.sh ... --gtest_filter='*Restore*'     # any gtest flag may follow
```

Upstream is device to cloud (`publishTopic`), downstream cloud to device
(`subscribeTopic`). **Use the topics of a device reserved for testing.** The
tests use random list names (`q` and 9 characters) and drop them again, but
they also publish `dbStatus` reports describing the test device.

Cleanup (`cloud/live_cleanup.h`): each test drops its lists and asks until the
cloud confirms they are gone. What fails is tried again after the last test,
and the result is printed (`Cleanup: ...`). If a run was stopped or crashed,
the next run on the same topics drops its lists before it starts: the names
are noted in `/build/cloud-lists` in the build volume. Only noted names are
ever dropped, and never those of a run that is still going on. Plain MQTT over
TCP only (no TLS). Exit code: 0 passed, 1 a test failed, 2 the server could
not be used (connection, credentials, or no answer to a `query`; checked once
before the tests start).

| Variable | Meaning |
|----------|---------|
| `QUARKDB_CLOUD_CLIENT_ID` | MQTT client id, if the broker expects a certain one (default random) |
| `QUARKDB_CLOUD_TIMEOUT_MS` | longest wait for an answer (default 10000) |
| `QUARKDB_CLOUD_QUIET_MS` | how long "nothing is sent" is watched (default 500) |
| `QUARKDB_CLOUD_MAX_INBOUND` | the device's `maxInboundBytes` (default the library's, 1024); raise it to look past a server that sends larger chunks |

Import/export tasks (`cloud/live_task_test.cpp`): the archive is uploaded to
and downloaded from dummy URLs (`mocks/MockHttpClient.h`, no network), and the
test itself hands `pushExport` / `pushImport` to the device. The real cloud
receives the `task` stage messages and the lists an import changed. Not
covered: the cloud sending the command, and a real file server.

The device is still the library on the mocked SPIFFS, Serial and ESP, with
the same sanitizers and for both platforms. MQTT is the real PubSubClient 2.8
over a socket (`cloud/mocks/WiFiClient.h`). The fixture in
`cloud/live_cloud_helpers.h` adds:

- **a probe**: `cloudStatus()` / `cloudCopy()` send a `query` / `restore` of
  their own and keep the answer from the device. `expectCloudMatches(list)`
  checks that the cloud holds the device's `inst`, `seq` and records (same
  records in the same order; the order of keys inside a record does not matter);
- **a faulty link**: `onSend` / `onReceive` fail, lose, change, repeat or
  reorder real messages, so faults need no scripted cloud.

| File | Covers |
|------|--------|
| `cloud/live_query_test.cpp` | `query` / `status`: `mid` correlation, several lists, up to date, lost / repeated / late answers, retries, cloud ahead, `disableSync()`, `dbStatus` |
| `cloud/live_oplog_test.cpp` | Every write path online and offline, acks, rollover, lost / repeated / failed ops, gap `request`, random changes over a bad link, timestamp rules, value fidelity, every selector operator |
| `cloud/live_snapshot_restore_test.cpp` | Chunked, empty, imported, interrupted and damaged snapshots; restore after a wipe (also of lists the sketch does not create) or loss, on demand, with changes in between; damaged, missing, repeated, swapped, oversized and abandoned restores |
| `cloud/live_delete_test.cpp` | Drop online, offline and lost, not offered back after a reboot, list created again, a device's whole life |

Not covered, because only the server can start them: `getReport`,
`pushImport` and `pushExport`. They are tested with mocks
(`cloud_report_status_test.cpp`, `cloud_task_test.cpp`).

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
  returns `nullptr` until they're implemented. `setMaxRecordSize()` is
  enforced for compact lists and imports only. The test build doesn't use
  `--gc-sections`, so any declared-but-undefined method that gets called
  fails the build.
- **Max records is enforced on add (plain and timestamp lists).** `addRecord()` fails and `addRecords()`
  stores only what fits once a plain or timestamp list holds `maxRecords` records. A
  timestamp batch is sorted and de-duplicated first; replacements of a stored
  `_ts` never need room, new records are admitted in `_ts` order while there
  is room. The CLI `set max_records=` reaches the processors too.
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
- **Timestamp lists.** `createTimedList(name)` adds the marker file
  `/__quarkdb__/<list>.ts` next to `<list>.jsonl`; its presence is what makes
  the list timestamp enabled (`isTimestampList()`). The marker is written
  before the data file and removed after it, and `createList()` / `createTimedList()` removes a
  stale marker, so a power cut in between never changes what a list is.
  Records must carry a root `_ts` integer in `[0, 2^53-1]` and at least one
  other field (a `_ts`-only object is refused on add and update, and a
  `_ts`-only stored line is not a record); they are stored with `_ts` as the
  first key, sorted, and unique (`addRecord()` with an existing `_ts`
  replaces). The marker caches the list state `{"count","last","size"}`
  (`DBUtils::read/write/clearTimestampState()`); it is trusted only while
  the list file has the cached size, written *before* an append with the
  values the append reaches, and cleared before a rewrite installs and
  written exactly after (`DBTimestampListWriter::commitRewrite()`), so a
  stale state can only overstate the list. A record newer than the stored
  ones is appended reading at most one byte of the list file (the
  `bytesRead()` hook checks this); anything else goes through the
  crash-safe rewrite. `getRecordCount()` answers from the state when it
  matches the file and never repairs it. Reads return
  `_ts` order; range queries are exclusive on both ends and stop reading at
  the first record past `endTime`; descending results are read back through
  the byte offsets of the matching lines (`File::position()` + `seek()`).
  `updateRecords()` without `_ts` in the update object rewrites every match in
  place keeping its `_ts`; with a valid `_ts` it first counts the matches and
  refuses more than one (`-1`, nothing written), otherwise the match is
  stored once at the new `_ts`. Lines without a valid `_ts` are skipped by
  reads/counts and dropped by the next rewrite.
- **Timestamps are `long long`.** `long` is 32 bits on ESP8266/ESP32 and cannot
  hold epoch milliseconds, so every timestamp parameter is `long long`; the
  filter compares numbers as `double` so 1 ms apart timestamps stay distinct.
- **Source layout.** `src/command/command_parser.cpp` is only the `QUARKDB>`
  entry point: it recognises the command and hands it to
  `command/reader/read_parser.cpp` (find, range, count, exportList, exportAll, aggregates) or
  `command/writer/write_parser.cpp` (create, createTimedList, add, update, delete, importList, importAll), with the
  text helpers both need in `command/command_utils.cpp`, and dispatches the
  cache commands (`enableCache`, `disableCache`, `setMaxCachedList`, `setMaxCacheRecordsSize`, `show cache`) to `DBCacheManager`. Likewise
  `utils/db_utils.cpp` holds names, files and json paths while
  `utils/memory_utils.cpp` holds heap planning, headroom, input size limits, and cache memory limits.
- **Cached lists.** `enableCachedList()` loads the records of a plain JSON list into
  `DBCacheManager` (`src/cache`; compact and timestamp lists are rejected). Reads and counts of a cached list come from
  memory; every write still goes to the file first and the memory copy is
  updated afterwards (`addRecord()`/`addRecords()` append, `updateRecords()`/`deleteRecords()`
  stage the rewritten records and swap them in once the new file is
  installed; any failure drops the memory copy so the next access reloads it
  from the file). Aggregates stream from SPIFFS, and `importList()` and `importAll()` unload the list and remove its `.cache` marker; `restoreFromCloud()` only drops the memory copy. Two limits apply to all cached lists together, the number of lists
  and the total record bytes; both setters clamp to
  `__QUARKDB_SYSTEM_MAX_CACHED_LISTS__` / `__QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__`
  (`utils/memory_utils.h`, different for ESP8266 and ESP32, so tests use
  the macros). All budget, heap and limit rules live in `DBMemoryUtils`.
  A list is also only loaded or grown while `ESP.getFreeHeap()` stays above
  `__QUARKDB_CACHE_MIN_FREE_HEAP__` (estimated from the file size before
  reading, checked again afterwards). A list that does not fit is served
  from the file without any error and is loaded again by the first
  read/write that finds it fits. Whether the cache of a list is enabled is
  persisted as an empty marker file `/__quarkdb__/<list>.cache`
  (`cachePath()` in the tests). `init()` drops the memory copies and resets
  the limits, like a reboot does, and scans nothing: the first read/write of
  a list looks for its marker and loads the list then (lazily, one list at a
  time). `disableCachedList()` and `isCachedListEnabled()` work from the
  marker and list files alone and never load anything. `getCacheStatus()`
  returns the same report as the `show cache` command. `show lists` ignores
  markers.
- **Cache storage.** Each cached list is one `JsonDocument` whose root is a
  `JsonArray` of the record objects, in file order (one document per list
  keeps the heap in few blocks and lets ArduinoJson share key strings).
  `getRecords()` walks that array, applies `DBFilterProcessor::filterParse()`
  to each object and copies the matches into the result document as objects,
  so results are always the same as a file based read; `cached_list_test.cpp`
  runs the full filter battery against both paths. The cache size of a list
  is still accounted as the JSON text length of its records.
