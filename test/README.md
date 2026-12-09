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

`docker/lsan.supp` is currently empty: `QuarkDB`, `DBReadProcessor`,
`DBWriteProcessor`, `DBFilterProcessor`, `CommandParser` and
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
| `mocks/Arduino.h` | `String` (Arduino semantics on top of `std::string`), `Print`, `Printable`, `Stream`, `byte`, `delay`, `millis`, a `HardwareSerial Serial` double and an `ESP` double (`getFreeHeap()`) |
| `mocks/FS.h` | `fs::File`, `fs::Dir` and an in-memory `SPIFFS` (`exists/open/remove/openDir`, ESP32 `open("/")` + `openNextFile`) |
| `mocks/SPIFFS.h`, `mocks/SPI.h` | Thin shims so the ESP32 includes compile |
| `mocks/mock_globals.cpp` | The single `Serial` and `SPIFFS` instances |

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
ESP.setFreeHeap(20000);               // what ESP.getFreeHeap() reports (1 MB after reset())
```

`unit/test_helpers.h` has the `QuarkDBTest` fixture: a fresh FS and an
initialised `QuarkDB db` for every test, plus `add()`, `update()`,
`seedPeople()` and `findNames()` helpers.

A handy trick used by the cached list tests: `SPIFFS.failOpen("r")` after
enabling a cache proves that an answer came from memory, since a file based
read would return `-1`.

## Layout

| File | Covers |
|------|--------|
| `unit/quarkdb_crud_test.cpp` | Public API: init, create/delete list, add, count, find (all operators, dot paths, `$eleMatch`, limits), update, delete, FS failure paths, and an end-to-end flow |
| `unit/filter_processor_test.cpp` | `DBFilterProcessor` matching rules in isolation |
| `unit/command_parser_test.cpp` | The `QUARKDB>` serial CLI, including `db.enableCache`, `db.disableCache`, `db.setMaxCachedList`, `db.setMaxCacheRecordsSize` and `show cache` |
| `unit/cached_list_test.cpp` | Cached lists: enable/disable, reads served from memory, writes kept in step with the file, in-memory filtering giving the same results as file reads for every filter, the list/size limits (clamping, falling back to the file, coming back when the list fits), persistence of the enabled state across `init()` via the `.cache` marker files, and failure/power-loss paths |
| `unit/db_utils_test.cpp` | List-name and digit validation |
| `unit/memory_utils_test.cpp` | `DBMemoryUtils`: limit clamping, the record byte budget, list slots and the free heap headroom |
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
- **Cached lists.** `enableCachedList()` loads the records of a list into
  `DBCacheManager` (`src/cache`). Reads and counts of a cached list come from
  memory; every write still goes to the file first and the memory copy is
  updated afterwards (`addRecord()` appends, `updateRecords()`/`deleteRecords()`
  stage the rewritten records and swap them in once the new file is
  installed; any failure drops the memory copy so the next access reloads it
  from the file). Two limits apply to all cached lists together, the number of lists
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
