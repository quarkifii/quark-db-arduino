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

//CLI implementation: entry point
//Examples in serial interface
//QUARKDB>db.create("test")
//QUARKDB>db.create("test", true)            compact list
//QUARKDB>db.createTimedList("series")       timestamp list
//QUARKDB>db.test.add({"test" : 22})
//QUARKDB>db.test.add([{"test" : 22}, {"test" : 23}])
//QUARKDB>db.test.find({"test" : 22})
//QUARKDB>db.test.find({"test" : 22}).aggregate("MAX" , "score")
//QUARKDB>db.test.find({}).aggregate("AVG" , "score").groupBy("location")
//QUARKDB>db.series.find({}).range(1793640000000, 1793650000000, -1)
//QUARKDB>db.delete("test")
//QUARKDB>db.exportList("test", "test.jsonl", false)
//QUARKDB>db.importList("test", "test.jsonl", false)
//QUARKDB>db.exportAll("quarkdb-export.dm")
//QUARKDB>db.importAll("quarkdb-export.dm")
//QUARKDB>db.enableCache("test")
//QUARKDB>db.disableCache("test")
//QUARKDB>db.setMaxCachedList(2)
//QUARKDB>db.setMaxCacheRecordsSize(2048)
//QUARKDB>show cache
// Read commands (find, count, exportList, exportAll) are handled by
// reader/read_parser.cpp and write commands (create, add, update, delete,
// importList, importAll) by writer/write_parser.cpp
#include "command_parser.h"
#include "command_utils.h"
#include "reader/read_parser.h"
#include "writer/write_parser.h"
#include "../reader/read_processor.h"
#include "../writer/write_processor.h"
#include "../utils/db_utils.h"
#include <ArduinoJson.h>
#include <limits.h>
#include <stdlib.h>

CommandParser::CommandParser(byte mode) {
  this->fileMode = mode;
  this->chipSelect = 0;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  this->maxListCount = __QUARKDB_MAX_LIST_COUNT__;
  this->readProcessor = NULL;
  this->writeProcessor = NULL;
  this->cacheManager = NULL;
  dbUtils = new DBUtils();
  readParser = new ReadCommandParser();
  writeParser = new WriteCommandParser();
}

CommandParser::~CommandParser() {
  delete writeParser;
  delete readParser;
  delete dbUtils;
}

//Initialize. The processors and the cache manager are not owned.
void CommandParser::init(DBReadProcessor* readProcessor, DBWriteProcessor* writeProcessor, DBCacheManager* cacheManager) {
  this->readProcessor = readProcessor;
  this->writeProcessor = writeProcessor;
  this->cacheManager = cacheManager;
  readParser->init(readProcessor, cacheManager);
  writeParser->init(writeProcessor);
}

// set max_records=.., set max_record_size=.. and set max_list_count=..
String CommandParser::processSetting(String mainRefCommand) {
  String value = mainRefCommand.substring(mainRefCommand.indexOf("=") + 1);
  value.trim();
  if (!dbUtils->isTokenDigit(value.c_str())) {
    return "ERROR:Invalid value";
  }
  if (mainRefCommand.startsWith("set max_records=")) {
    setMaxRecords(atoi(value.c_str()));
    return " Successfully set";
  }
  if (mainRefCommand.startsWith("set max_record_size=")) {
    setMaxRecordSize(atoi(value.c_str()));
    return " Successfully set";
  }
  setMaxListCount(atoi(value.c_str()));
  return " Successfully set to " + String(maxListCount);
}

//Process command to parse out different types of commands
String CommandParser::processCommand(String cmd) {
  String coreCmd = cmd.substring(8);
  String mainCommand = coreCmd.substring(0,coreCmd.indexOf("("));
  String mainRefCommand = String(coreCmd);
  mainRefCommand.trim();
  if (mainRefCommand.startsWith("set max_records=") || mainRefCommand.startsWith("set max_record_size=") || mainRefCommand.startsWith("set max_list_count=")) {
    return processSetting(mainRefCommand);
  }
  if (mainRefCommand.startsWith("show lists")) {
    return readProcessor->getListNames();
  }
  if (mainRefCommand.startsWith("show cache")) {
    if (cacheManager == NULL) {
      return "ERROR:Cache not available";
    }
    return cacheManager->getCacheStatus();
  }
  // db.create(..) and db.delete(..) have one dot, list operations such as
  // db.<list>.add(..) have two, so a list named e.g. "createdItems" is not
  // mistaken for the create command
  int dotCount = 0;
  for (unsigned int i = 0; i < mainCommand.length(); i++) {
    if (mainCommand[i] == '.') {
      dotCount++;
    }
  }
  char* token = strtok((char*)mainCommand.c_str(), ".");
  short tokenCount = 0;
  String listName = "";
  while (token != NULL) {
    String tokStr = String(token);
    tokStr.trim();
    if (tokenCount == 0 and tokStr != "db") {
      return "ERROR:Invalid command -> " + tokStr;
    }
    if (tokenCount == 1 && tokStr.length() == 0) {
      return "ERROR:Invalid command -> Empty db";
    }
    if (tokenCount == 1 && dotCount == 1 && (tokStr == "create" || tokStr == "createTimedList" || tokStr == "delete" || tokStr == "importList" || tokStr == "exportList" || tokStr == "exportAll" || tokStr == "importAll")) {
      String fullCommand = CommandUtils::sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      if (tokStr == "create") return writeParser->processCreateCommand(coreCmd);
      if (tokStr == "createTimedList") return writeParser->processCreateTimedListCommand(coreCmd);
      if (tokStr == "delete") return writeParser->processDeleteCommand(coreCmd);
      if (tokStr == "importList") return writeParser->processImportList(coreCmd);
      if (tokStr == "exportList") return readParser->processExportList(coreCmd);
      if (tokStr == "exportAll") return readParser->processExportAll(coreCmd);
      return writeParser->processImportAll(coreCmd);
    }
    if (tokenCount == 1 && dotCount == 1 && (tokStr == "enableCache" || tokStr == "disableCache")) {
      String fullCommand = CommandUtils::sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      String lName = CommandUtils::preProcessCommand(coreCmd);
      if (lName.startsWith("ERROR:")) {
        return lName;
      }
      return tokStr == "enableCache" ? processEnableCache(lName) : processDisableCache(lName);
    }
    if (tokenCount == 1 && dotCount == 1 && (tokStr == "setMaxCachedList" || tokStr == "setMaxCacheRecordsSize")) {
      String fullCommand = CommandUtils::sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      String value = preProcessNumberCommand(coreCmd);
      if (value.startsWith("ERROR:")) {
        return value;
      }
      return tokStr == "setMaxCachedList" ? processSetMaxCachedList(value) : processSetMaxCacheRecordsSize(value);
    }
    if (tokenCount == 1 && tokStr.length() > 0) {
      listName = tokStr;
    }
    if (tokenCount == 2 && tokStr.length() > 0) {
      return processListCommand(listName, tokStr, coreCmd, mainRefCommand);
    }
    tokenCount++;
    if (tokenCount == 3) {
      break;
    }
    token = strtok(NULL, ".");
  }
  return "Invalid Command -> " + cmd.substring(8);
}

// db.<list>.<command>(..): find and count go to the read parser, add, update
// and delete to the write parser
String CommandParser::processListCommand(String listName, String command, String coreCmd, String mainRefCommand) {
  if (command.startsWith("find", 0)) {
    return readParser->processFind(listName, mainRefCommand);
  }
  if (command.startsWith("count", 0)) {
    return readParser->processGetCount(listName);
  }
  bool isAdd = command.startsWith("add", 0);
  bool isUpdate = command.startsWith("update", 0);
  bool isDelete = command.startsWith("delete", 0);
  if (!isAdd && !isUpdate && !isDelete) {
    return "Invalid Command -> " + coreCmd;
  }
  String commandList = CommandUtils::sterilizeCommandList(coreCmd , mainRefCommand);
  if (commandList.startsWith("ERROR:")) return commandList;
  String json = (isAdd && commandList.startsWith("[") && commandList.endsWith("]"))
                    ? commandList
                    : CommandUtils::preProcessListCommand(commandList);
  if (json.startsWith("ERROR:")) {
    return json;
  }
  if (isAdd) {
    return writeParser->processAdd(listName, json);
  }
  if (isUpdate) {
    return writeParser->processUpdate(listName, json);
  }
  return writeParser->processDelete(listName, json);
}

// Preprocess command carrying a single non-negative number, e.g. db.setMaxCachedList(2)
String CommandParser::preProcessNumberCommand(String command) {
  String value = command.substring(command.indexOf("(") + 1, command.lastIndexOf(")"));
  value.trim();
  if (!dbUtils->isTokenDigit(value.c_str())) {
    return "ERROR:Invalid value. Pass a positive number ->" + command;
  }
  return value;
}
// Process enabling the cache of a list
String CommandParser::processEnableCache(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return "ERROR:1 to 12 alphanumeric , _ , - characters allowed only ->" + listName;
  }
  if (cacheManager == NULL) {
    return "ERROR:Cache not available";
  }
  if (cacheManager->enableList(listName)) {
    if (cacheManager->isCached(listName)) {
      return "Successfully enabled cache ->" + listName;
    }
    return "Successfully enabled cache ->" + listName + " [not in memory yet, cache limits reached]";
  }
  return "Failed to enable cache ->" + listName;
}
// Process disabling the cache of a list
String CommandParser::processDisableCache(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return "ERROR:1 to 12 alphanumeric , _ , - characters allowed only ->" + listName;
  }
  if (cacheManager == NULL) {
    return "ERROR:Cache not available";
  }
  if (cacheManager->disableList(listName)) {
    return "Successfully disabled cache ->" + listName;
  }
  return "Failed to disable cache ->" + listName;
}
// Digits-only string to int, clamped so a huge number cannot overflow
static int parseLimit(const String& value) {
  long parsed = strtol(value.c_str(), NULL, 10);
  if (parsed > INT_MAX) {
    return INT_MAX;
  }
  return (int)parsed;
}
// Process setting the max number of cached lists
String CommandParser::processSetMaxCachedList(String value) {
  if (cacheManager == NULL) {
    return "ERROR:Cache not available";
  }
  cacheManager->setMaxCachedLists(parseLimit(value));
  return "Successfully set max cached lists -> " + String(cacheManager->getMaxCachedLists()) + " [system limit : " + String(__QUARKDB_SYSTEM_MAX_CACHED_LISTS__) + "]";
}
// Process setting the max cached record bytes
String CommandParser::processSetMaxCacheRecordsSize(String value) {
  if (cacheManager == NULL) {
    return "ERROR:Cache not available";
  }
  cacheManager->setMaxCacheRecordsSize(parseLimit(value));
  return "Successfully set max cache records size -> " + String(cacheManager->getMaxCacheRecordsSize()) + " bytes [system limit : " + String(__QUARKDB_SYSTEM_MAX_CACHE_RECORDS_SIZE__) + " bytes]";
}

// Sets the max records shown by the CLI; "set max_records=" passes it on
// to the processors as QuarkDB::setMaxRecords() does
void CommandParser::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
  readParser->setMaxRecords(maxRecords);
  if (readProcessor != NULL) {
    readProcessor->setMaxRecords(maxRecords);
  }
  if (writeProcessor != NULL) {
    writeProcessor->setMaxRecords(maxRecords);
  }
}

// Sets the max number of lists; "set max_list_count=" passes it on to the
// processors, which enforce it and cap it at __QUARKDB_MAX_EXPORT_LISTS__
void CommandParser::setMaxListCount(int maxListCount) {
  this->maxListCount = dbUtils->clampMaxListCount(maxListCount);
  if (readProcessor != NULL) {
    readProcessor->setMaxListCount(maxListCount);
  }
  if (writeProcessor != NULL) {
    writeProcessor->setMaxListCount(maxListCount);
  }
}

// Sets the max record size. The processors plan their record buffers from
// it, so "set max_record_size=" passes it on to them as well
void CommandParser::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
  readParser->setMaxRecordSize(maxRecordSize);
  if (readProcessor != NULL) {
    readProcessor->setMaxRecordSize(maxRecordSize);
  }
  if (writeProcessor != NULL) {
    writeProcessor->setMaxRecordSize(maxRecordSize);
  }
}

int CommandParser::getMaxRecords() const {
  return this->maxRecords;
}

int CommandParser::getMaxRecordSize() const {
  return this->maxRecordSize;
}

int CommandParser::getMaxListCount() const {
  return this->maxListCount;
}
