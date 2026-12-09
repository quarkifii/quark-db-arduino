# QuarkDB host unit tests

Runs QuarkDB's real `src/` code on a PC (Linux / WSL / macOS) with GoogleTest.
No board, SPIFFS or Arduino core is needed: the hardware APIs are swapped for
small in-memory mocks at include time. The library code itself is unchanged.

## Running

```bash
cd test
./run_tests.sh            # build + run for both ESP8266 and ESP32 code paths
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
| `mocks/Arduino.h` | `String` (Arduino semantics on top of `std::string`), `Print`, `Printable`, `Stream`, `byte`, `delay`, `millis`, a `HardwareSerial Serial` double and an `EspClass ESP` double with settable heap figures |
| `mocks/FS.h` | `fs::File`, `fs::Dir` and an in-memory `SPIFFS` (`exists/open/remove/openDir`, ESP32 `open("/")` + `openNextFile`) |
| `mocks/SPIFFS.h`, `mocks/SPI.h` | Thin shims so the ESP32 includes compile |
| `mocks/mock_globals.cpp` | The single `Serial`, `SPIFFS` and `ESP` instances |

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
Serial.feed("QUARKDB>db.x.count()\n"); // drive processSerialCommand()
Serial.output();                      // everything the library printed
ESP.setFreeHeap(5000);                // board is low on heap (largest block too)
ESP.setMaxFreeBlock(500);             // fragmented heap: total fine, no big block
ESP.reset();                          // back to 40000 bytes free
```

`unit/test_helpers.h` has the `QuarkDBTest` fixture: a fresh FS and an
initialised `QuarkDB db` for every test, plus `add()`, `update()`,
`seedPeople()` and `findNames()` helpers. `seedPeople()` is also the data set
behind the aggregate tests; its records are listed at the top of
`unit/quarkdb_aggregate_test.cpp`.

## Layout

| File | Covers |
|------|--------|
| `unit/quarkdb_crud_test.cpp` | Public API: init, create/delete list, add, count, find (all operators, dot paths, `$eleMatch`, limits), update, delete, FS failure paths, and an end-to-end flow |
| `unit/quarkdb_aggregate_test.cpp` | Public API: `getAggregate()` (value and `double*` forms) and `getAggregateByGroup()`: every type, selectors, json paths (`a.b`, `a[0]`, `a.0`), skipped records (missing, null, non-numeric, non-scalar group key), empty/no-match lists, two decimal rounding and single precision noise, large values, group ordering and value types, every error path |
| `unit/aggregate_processor_test.cpp` | `DBAggregateProcessor` and `DBAggregateGroups` in isolation: type names, validity boundaries, `roundValue`/`isIntegral`/`formatNumber`, accumulation and grouping rules |
| `unit/filter_processor_test.cpp` | `DBFilterProcessor` matching rules in isolation, including bracket paths |
| `unit/command_parser_test.cpp` | The `QUARKDB>` serial CLI end to end: the `CommandParser` entry point dispatching to `ReadCommandParser` (find, count, the `find(..).aggregate(..).groupBy(..)` chain) and `WriteCommandParser` (create, add, update, delete), with every error message |
| `unit/command_utils_test.cpp` | `CommandUtils` text helpers in isolation: command shape checks, list name / json extraction, `findClosingParen()` with strings and nesting, quoted argument splitting |
| `unit/db_utils_test.cpp` | List-name and digit validation, `navigateJsonPath()` for every supported and malformed path form |
| `unit/load_limits_test.cpp` | Load and resource limits: 2 KB documents and 300 records of max size, the heap headroom check (`DBMemoryUtils::hasHeapRoom()`) refusing large records, fragmented heaps and aggregate groups on every scanning operation, recovery once heap is back, and the 64 character json path limit in the API and CLI |
| `unit/mock_fs_test.cpp` | Checks that the mock filesystem behaves correctly |
| `unit/power_loss_test.cpp` | Crash safety: power cut while writing `.tmp`, before or during the remove of `.jsonl` (including a half-erased file), during recovery, and mid-append, plus recovery on every operation |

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
- **Error codes.** `getRecords()`, `getRecordCount()`, `updateRecords()` and
  `deleteRecords()` all return `-1` for a missing or invalid list, a bad
  selector, or a filesystem error.
- **TBD stubs.** `removeRecords()` and `removeAllLists()` return `false` and
  `getDBStat()` returns `nullptr` until they're implemented. The processor
  `setMaxRecords()`/`setMaxRecordSize()` store the value but don't enforce it
  yet. The test build doesn't use `--gc-sections`, so any declared-but-undefined
  method that gets called fails the build.
- **Update replaces.** `updateRecords()` replaces the whole document instead
  of merging fields. The tests treat this as intended behaviour.
- **Aggregates.** `getAggregate()` streams the list once and never builds the
  result array, so it is not limited by `setMaxRecords()`. Every value is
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
  `updateRecords`, `deleteRecords`, the aggregates) calls
  `DBMemoryUtils::hasRoomForRecord()` before parsing a record, and
  `DBAggregateGroups::add()` calls `DBMemoryUtils::hasHeapRoom()` before
  creating a group (`src/utils/memory_utils.cpp`). Both read the mocked `ESP` heap figures and refuse (return `-1`,
  print `ERROR: Not enough free memory ...`) when less than
  `__QUARKDB_MIN_FREE_HEAP__` (4096) would remain or no free block is large
  enough. The `QuarkDBTest` fixture resets `ESP` to 40000 bytes free, so the
  checks pass unless a test lowers the heap on purpose. On a host build
  without `ESP8266`/`ESP32` defined `hasHeapRoom()` always returns true.
- **Json paths.** `DBUtils::navigateJsonPath()` is shared by filters and
  aggregates. Aggregate and group by paths are limited to
  `__QUARKDB_MAX_PATH_LEN__` (64) characters. Malformed paths (`a..b`, `.a`, `a.`, `a[`, `a[x]`, `a[-1]`) and
  indexes longer than 9 digits match nothing instead of erroring.
- **Not fixed yet:** the classes never free the helpers they create with
  `new` (see `docker/lsan.supp`).
- **Source layout.** `src/command/command_parser.cpp` is only the `QUARKDB>`
  entry point: it recognises the command and hands it to
  `command/reader/read_parser.cpp` (find, count, aggregates) or
  `command/writer/write_parser.cpp` (create, add, update, delete), with the
  text helpers both need in `command/command_utils.cpp`. Likewise
  `utils/db_utils.cpp` holds names, files and json paths while
  `utils/memory_utils.cpp` holds the heap headroom and input size limits.
