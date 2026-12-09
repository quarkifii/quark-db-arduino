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
`DBReadProcessor`, `DBWriteProcessor`, `DBFilterProcessor` and
`CommandParser` constructors. These classes have no destructors. That's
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
| `mocks/Arduino.h` | `String` (Arduino semantics on top of `std::string`), `Print`, `Printable`, `Stream`, `byte`, `delay`, `millis`, and a `HardwareSerial Serial` double |
| `mocks/FS.h` | `fs::File` (`read/write/seek/position/size`), `fs::Dir` and an in-memory `SPIFFS` (`exists/open/remove/rename/openDir`, ESP32 `open("/")` + `openNextFile`) |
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
SPIFFS.bytesRead(path);               // bytes read from a file since reset()/resetStats()
SPIFFS.resetStats();                  // zero the read counters
Serial.feed("QUARKDB>db.x.count()\n"); // drive processSerialCommand()
Serial.output();                      // everything the library printed
```

`unit/test_helpers.h` has the `QuarkDBTest` fixture: a fresh FS and an
initialised `QuarkDB db` for every test, plus `add()`, `update()`,
`seedPeople()` and `findNames()` helpers, and the `listPath()`, `tmpPath()`,
`newPath()` and `tsMarkerPath()` helpers for the files of a list.

## Library layout (what the tests exercise)

Reads and writes are split by list kind so that plain and timestamp logic
never mix in one function:

| Class | Role |
|-------|------|
| `DBReadProcessor` / `DBWriteProcessor` | Facades used by `QuarkDB` and the CLI. Validate the list name, recover an interrupted rewrite, check the list exists, then hand over to the reader/writer of the list's kind (`resolveList()`). `DBWriteProcessor` also owns the list lifecycle (`createList`/`deleteList`, marker file). |
| `DBListReader` (abstract) | Common reading: `nextRecordLine()` (skips blank/invalid lines), `matches()`, `countRecords()`, result array building. Subclasses define `isRecordLine()` and `getRecords()` |
| `DBPlainListReader` | Any JSON line is a record; insertion order |
| `DBTimestampListReader` | A record needs a valid `_ts` plus another field; `_ts` order, `getRecordsInRange()`, `countRecords()` from the cached state when it matches the file |
| `DBListWriter` (abstract) | Common writing: `appendLines()`, the crash-safe `beginRewrite()`/`commitRewrite()` pair, `rewriteMatches()` (drop or replace matches), `countMatches()`, `allowedNewRecords()`. Uses the reader of its kind. Subclasses define `prepareRecord()`, `addRecords()`, `updateRecords()`, `replacementLine()` |
| `DBPlainListWriter` | Append what fits; update replaces whole records |
| `DBTimestampListWriter` | `_ts` validation and `_ts`-first serialisation, sort + merge insert with capacity, keep-`_ts` and move-`_ts` updates, the cached list state in the marker |

## Layout

| File | Covers |
|------|--------|
| `unit/quarkdb_crud_test.cpp` | Public API: init, create/delete list, add, count, find (all operators, dot paths, `$eleMatch`, limits), update, delete, FS failure paths, and an end-to-end flow |
| `unit/timestamp_list_test.cpp` | Timestamp lists: `createList(name, true)` and the marker file, `_ts` validation (every invalid format, 0 and 2^53-1 boundaries), sorted storage with `_ts` first, replacement on equal `_ts`, ordered reads, exclusive time ranges (ascending/descending, limits, empty/reversed/open intervals, >255 records), the three update modes (keep `_ts`, move single match, refuse several matches), refusal of `_ts`-only records on add/batch/update and of `_ts`-only stored lines, the cached state in the marker (content after each operation, appends reading at most one byte, rebuild after torn/edited files and empty/corrupt/old-version markers), max records on single/batch adds (replacements vs new records, lowered limits, zero), batch `addRecords()`, a randomised model check of the sorted-unique-bounded invariant, and a logging scenario |
| `unit/filter_processor_test.cpp` | `DBFilterProcessor` matching rules in isolation, including exact comparison of epoch millisecond values |
| `unit/command_parser_test.cpp` | The `QUARKDB>` serial CLI, including `db.create("x", true)`, `find({}).range(start, end, order)`, array `add([...])` and `show lists` marking timestamp lists |
| `unit/db_utils_test.cpp` | List-name and digit validation, `_ts` validation, the fast line timestamp parser and its fallback, `_ts`-first serialisation, CLI timestamp text parsing |
| `unit/mock_fs_test.cpp` | Checks that the mock filesystem behaves correctly |
| `unit/power_loss_test.cpp` | Crash safety: power cut while writing `.tmp`, before or during the remove of `.jsonl` (including a half-erased file), during recovery, and mid-append, plus recovery on every operation; the same for timestamp list inserts/updates, for the marker file during create/delete, and for the cached state around an append and a rewrite install |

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
  `setMaxRecordSize()` stores the value but doesn't enforce it yet. The test
  build doesn't use `--gc-sections`, so any declared-but-undefined method that
  gets called fails the build.
- **Max records is enforced on add.** `addRecord()` fails and `addRecords()`
  stores only what fits once a list holds `maxRecords` records (counted with
  the same rule as `getRecordCount()`, via `DBUtils::countRecords()`). A
  timestamp batch is sorted and de-duplicated first; replacements of a stored
  `_ts` never need room, new records are admitted in `_ts` order while there
  is room. The CLI `set max_records=` now reaches the processors too.
- **Update replaces.** `updateRecords()` replaces the whole document instead
  of merging fields. The tests treat this as intended behaviour.
- **Timestamp lists.** `createList(name, true)` adds the marker file
  `/__quarkdb__/<list>.ts` next to `<list>.jsonl`; its presence is what makes
  the list timestamp enabled (`isTimestampList()`). The marker is written
  before the data file and removed after it, and `createList()` removes a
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
- **Not fixed yet:** the `CommandParser` constructor assigns `fileMode` and
  `chipSelect` to themselves, and the classes never free the helpers they
  create with `new` (see `docker/lsan.supp`).
