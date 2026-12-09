// The MIT License (MIT)
//
// Copyright (c) 2024 Quarkifi Technologies Pvt Ltd
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include "db_utils.h"
#include "format_utils.h"
#include <ArduinoJson.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif


DBUtils::DBUtils() {

}

bool DBUtils::isTokenDigit(const char* instr) {
  if (strlen(instr) == 0) {
    return false;
  }
  for (size_t i = 0; i < strlen(instr); i++) {
    if (isdigit(instr[i])) {
      continue;
    }
    return false;
  }
  return true;
}


// File holding the records of a list (JSON lines or compact, see
// utils/format_utils.h; the extension is the same for both)
String DBUtils::getListFileName(String listName) {
  return QUARKDB_FOLDER + listName + ".jsonl";
}

// Temp file a list is rewritten into. Only ever incomplete: once fully
// written it is renamed to the ".new" file
String DBUtils::getTempFileName(String listName) {
  return QUARKDB_FOLDER + listName + ".tmp";
}

// Fully written replacement for the list file, waiting to be installed
String DBUtils::getNewFileName(String listName) {
  return QUARKDB_FOLDER + listName + ".new";
}

// Absolute SPIFFS path for a user supplied import/export file name, or ""
// when it cannot be used: empty, a directory, or longer than SPIFFS allows
String DBUtils::normalizeFilePath(String filePath) {
  filePath.trim();
  if (filePath.length() == 0) {
    return "";
  }
  if (!filePath.startsWith("/")) {
    filePath = "/" + filePath;
  }
  if (filePath.endsWith("/") || filePath.length() > __QUARKDB_MAX_PATH_LEN__) {
    return "";
  }
  return filePath;
}

// True for paths inside the folder that holds the list files
bool DBUtils::isDBPath(String filePath) {
  return filePath.startsWith(QUARKDB_FOLDER);
}

// True when the list stores its records in the compact format. A list whose
// rewrite was interrupted mid-swap is judged by its pending ".new" file.
bool DBUtils::isCompactList(String listName) {
  String fileName = getListFileName(listName);
  if (!SPIFFS.exists(fileName)) {
    fileName = getNewFileName(listName);
  }
  File file = SPIFFS.open(fileName, "r");
  if (!file) {
    return false;
  }
  bool compact = DBFormatUtils::readMagic(file, QUARKDB_COMPACT_MAGIC);
  file.close();
  return compact;
}

// List name for a file in the DB folder, or "" if the file is not a list.
// A ".new" file without its list file is a list whose rewrite was
// interrupted mid-swap; it is still listed and gets installed on its next
// access. ".tmp" files are incomplete and never listed.
String DBUtils::listNameFromPath(String path) {
  if (!path.startsWith(QUARKDB_FOLDER)) {
    return "";
  }
  String name = path.substring(path.lastIndexOf("/") + 1, path.lastIndexOf("."));
  if (path.endsWith(".jsonl")) {
    return name;
  }
  if (path.endsWith(".new") && !SPIFFS.exists(getListFileName(name))) {
    return name;
  }
  return "";
}

// Names of all lists in the file system, in directory order
bool DBUtils::listNames(std::vector<String>* names) {
  #if defined (ESP8266)
    Dir dir = SPIFFS.openDir("/");
    while (dir.next()) {
      String listName = listNameFromPath(dir.fileName());
      if (listName != "") {
        names->push_back(listName);
      }
    }
    return true;
  #elif defined(ESP32)
    File root = SPIFFS.open("/");
    if (!root.isDirectory()) {
      Serial.println(" - not a directory");
      return false;
    }
    File file = root.openNextFile();
    while (file) {
      String listName = listNameFromPath(String(file.path()));
      if (listName != "") {
        names->push_back(listName);
      }
      file.close();
      file = root.openNextFile();
    }
    root.close();
    return true;
  #else
    return false;
  #endif
}

// Number of lists in the file system, or -1 on error
int DBUtils::listCount() {
  std::vector<String> names;
  if (!listNames(&names)) {
    return -1;
  }
  return (int)names.size();
}

// A max list count setting: at least 1, at most the hard limit
int DBUtils::clampMaxListCount(int maxListCount) {
  if (maxListCount < 1) {
    return 1;
  }
  if (maxListCount > __QUARKDB_MAX_EXPORT_LISTS__) {
    return __QUARKDB_MAX_EXPORT_LISTS__;
  }
  return maxListCount;
}

// Replaces the list file with the ".new" file. SPIFFS rename fails when the
// target exists, so the list file is removed first.
bool DBUtils::installNewFile(String listName) {
  String fileName = getListFileName(listName);
  if (SPIFFS.exists(fileName) && !SPIFFS.remove(fileName)) {
    return false;
  }
  return SPIFFS.rename(getNewFileName(listName), fileName);
}

// Completes or rolls back a list rewrite interrupted by a power loss.
// A rewrite goes: write ".tmp" -> rename to ".new" -> remove ".jsonl" ->
// rename ".new" to ".jsonl". The file names alone tell what happened, without
// relying on whether a remove finished:
//  - ".tmp" is always incomplete and is discarded
//  - ".new" is always complete and replaces the list file
bool DBUtils::recoverList(String listName) {
  String tempFileName = getTempFileName(listName);
  if (SPIFFS.exists(tempFileName) && !SPIFFS.remove(tempFileName)) {
    return false;
  }
  if (SPIFFS.exists(getNewFileName(listName))) {
    return installNewFile(listName);
  }
  return true;
}

// Sync metadata of a list: instance id, sequence counter and options
String DBUtils::getSyncMetaFileName(String listName) {
  return "/__quarkdb__/" + listName + ".sync";
}

// Oplog of a list: one JSON line per change not yet dropped by rollover
String DBUtils::getOplogFileName(String listName) {
  return "/__quarkdb__/" + listName + ".oplog";
}

// Staging file a cloud snapshot is written to before it replaces the list
String DBUtils::getRestoreFileName(String listName) {
  return "/__quarkdb__/" + listName + ".rst";
}

// Hex id from the hardware random source plus uptime and a counter, so two
// lists created in the same run or the same list created on two boots differ
String DBUtils::generateInstanceId() {
  static unsigned int counter = 0;
  counter++;
  char buf[24];
  snprintf(buf, sizeof(buf), "%08lx%04lx%04x", randomValue(), millis() & 0xffffUL, counter & 0xffffU);
  return String(buf);
}

unsigned long DBUtils::randomValue() {
  #if defined (ESP8266)
    return ESP.random();
  #elif defined(ESP32)
    return esp_random();
  #else
    return (unsigned long)rand();
  #endif
}

// Bitwise so no 1 KB table is needed in flash; only used for snapshots
unsigned long DBUtils::crc32(unsigned long crc, const char* data, size_t length) {
  unsigned long c = (~crc) & 0xFFFFFFFFUL;
  for (size_t i = 0; i < length; i++) {
    c ^= (unsigned char)data[i];
    for (int bit = 0; bit < 8; bit++) {
      c = (c & 1UL) ? (c >> 1) ^ 0xEDB88320UL : c >> 1;
    }
  }
  return (~c) & 0xFFFFFFFFUL;
}

bool DBUtils::validateListName(const char* instr) {
  if(strlen(instr) == 0 || strlen(instr) > __QUARKDB_MAX_LIST_NAME_LEN__) {
    return false;
  }
  for (size_t i = 0; i < strlen(instr); i++) {
    if (isalpha(instr[i])) {
      continue;
    }
    if (isdigit(instr[i])) {
      continue;
    }
    if (instr[i] == '_') {
      continue;
    }
    if (instr[i] == '-') {
      continue;
    }
    return false;
  }
  return true;
}
