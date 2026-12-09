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


//CLI implementation
//Examples in serial interface
//QUARKDB>db.create("test")
//QUARKDB>db.test.add({"test" : 22})
//QUARKDB>db.test.find({"test" : 22})
//QUARKDB>db.delete("test")
//QUARKDB>db.enableCache("test")
//QUARKDB>db.disableCache("test")
//QUARKDB>db.setMaxCachedList(2)
//QUARKDB>db.setMaxCacheRecordsSize(2048)
//QUARKDB>show cache
#include "../reader/read_processor.h"
#include "../writer/write_processor.h"
#include "command_parser.h"
#include "../utils/db_utils.h"
#include <ArduinoJson.h>
#include <SPI.h>
#include <FS.h>
#if defined (ESP32)
#include <SPIFFS.h>
#endif
#include <limits.h>
#include <stdlib.h>

CommandParser::CommandParser(byte mode) {
  this->fileMode = mode;
  this->chipSelect = 0;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  this->readProcessor = NULL;
  this->writeProcessor = NULL;
  this->cacheManager = NULL;
  dbUtils = new DBUtils();
}

CommandParser::~CommandParser() {
  delete dbUtils;
}

//Initialize. The processors and the cache manager are not owned.
void CommandParser::init(DBReadProcessor* readProcessor, DBWriteProcessor* writeProcessor, DBCacheManager* cacheManager) {
  this->readProcessor = readProcessor;
  this->writeProcessor = writeProcessor;
  this->cacheManager = cacheManager;
}
String sterilizeCommandPart(String tokStr) {
 String fullCommand = tokStr.substring(tokStr.indexOf("("));
 if(!fullCommand.startsWith("(") || fullCommand.lastIndexOf(")") != (int)fullCommand.length() - 1) {
  return "ERROR:Use valid command";
 }
 return "";
}
String sterilizeCommandList(String tokStr , String mainRefCommand) {
 String error = sterilizeCommandPart(tokStr);
 if(error != "") {
  return error;
 }
 String commandList = mainRefCommand.substring(mainRefCommand.indexOf("(") + 1, mainRefCommand.lastIndexOf(")"));
 commandList.trim();
 return commandList;
}


//Process command to parse out different types of commands
String CommandParser::processCommand(String cmd) {
  String coreCmd = cmd.substring(8);
  String mainCommand = coreCmd.substring(0,coreCmd.indexOf("("));
  String mainRefCommand = String(coreCmd);
  mainRefCommand.trim();
  if (mainRefCommand.startsWith("set max_records=")) {
    String maxRecordsIn = mainRefCommand.substring(mainRefCommand.indexOf("=") + 1);
    maxRecordsIn.trim();
    if (dbUtils->isTokenDigit(maxRecordsIn.c_str())) {
      int maxRecordsInt = atoi(maxRecordsIn.c_str());
      this->maxRecords = maxRecordsInt;
      return " Successfully set";
    } else {
      return "ERROR:Invalid value";
    }
  }
  if (mainRefCommand.startsWith("set max_record_size=")) {
    String maxRecordSizeIn = mainRefCommand.substring(mainRefCommand.indexOf("=") + 1);
    maxRecordSizeIn.trim();
    if (dbUtils->isTokenDigit(maxRecordSizeIn.c_str())) {
      int maxRecordSizeInt = atoi(maxRecordSizeIn.c_str());
      this->maxRecordSize = maxRecordSizeInt;
      return " Successfully set";
    } else {
      return "ERROR:Invalid value";
    }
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
    if (tokenCount == 1 && dotCount == 1 && tokStr == "create") {
      String fullCommand = sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      String lName = preProcessCommand(coreCmd);
      if (!lName.startsWith("ERROR:")) {
        return processCreate(lName);
      }
      return lName;
    }
    if (tokenCount == 1 && dotCount == 1 && tokStr == "delete") {
      String fullCommand = sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      String lName = preProcessCommand(coreCmd);
      if (!lName.startsWith("ERROR:")) {
        return processDelete(lName);
      }
      return lName;
    }
    if (tokenCount == 1 && dotCount == 1 && (tokStr == "enableCache" || tokStr == "disableCache")) {
      String fullCommand = sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      String lName = preProcessCommand(coreCmd);
      if (lName.startsWith("ERROR:")) {
        return lName;
      }
      return tokStr == "enableCache" ? processEnableCache(lName) : processDisableCache(lName);
    }
    if (tokenCount == 1 && dotCount == 1 && (tokStr == "setMaxCachedList" || tokStr == "setMaxCacheRecordsSize")) {
      String fullCommand = sterilizeCommandPart(coreCmd);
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
    if (tokenCount == 2 && tokStr.length() > 0 && tokStr.startsWith("add", 0)) {
      String commandList = sterilizeCommandList(coreCmd , mainRefCommand);
      if (commandList.startsWith("ERROR:")) return commandList;
      String json = preProcessListCommand(listName, commandList);
      if (!json.startsWith("ERROR:")) {
        return processAdd(listName, json);
      }
      return json;
    }
    if (tokenCount == 2 && tokStr.length() > 0 && tokStr.startsWith("find", 0)) {
      String commandList = sterilizeCommandList(coreCmd , mainRefCommand);
      if (commandList.startsWith("ERROR:")) return commandList;
      String json = preProcessListCommand(listName, commandList);
      if (!json.startsWith("ERROR:")) {
        return processGet(listName, json);
      }
      return json;
    }
    if (tokenCount == 2 && tokStr.length() > 0 && tokStr.startsWith("count", 0)) {
       return processGetCount(listName);
    }
    if (tokenCount == 2 && tokStr.length() > 0 && tokStr.startsWith("update", 0)) {
      String commandList = sterilizeCommandList(coreCmd , mainRefCommand);
      if (commandList.startsWith("ERROR:")) return commandList;
      String json = preProcessListCommand(listName, commandList);
      if (!json.startsWith("ERROR:")) {
        return processSet(listName, json);
      }
      return json;
    }
    if (tokenCount == 2 && tokStr.length() > 0 && tokStr.startsWith("delete", 0)) {
      String commandList = sterilizeCommandList(coreCmd , mainRefCommand);
      if (commandList.startsWith("ERROR:")) return commandList;
      String json = preProcessListCommand(listName, commandList);
      if (!json.startsWith("ERROR:")) {
        return processDelete(listName, json);
      }
      return json;
    }
    tokenCount++;
    if (tokenCount == 3) {
      break;
    }
    token = strtok(NULL, ".");
  }
  return "Invalid Command -> " + cmd.substring(8);
}

// Preprocess command to create and delete list
String CommandParser::preProcessCommand(String command) {
  String listName = command.substring(command.indexOf("(") + 1, command.lastIndexOf(")"));
  listName.trim();
  if (!listName.startsWith("\"") || listName.lastIndexOf("\"") != (int)listName.length() - 1) {
    return "ERROR:Enclose list name in double quotes(\")";
  }
  String fList = listName.substring(listName.indexOf("\"") + 1, listName.lastIndexOf("\""));
  fList.trim();
  if (fList.length() == 0) {
    return "ERROR:Empty List Name ->" + command;
  }
  return fList;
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

// Preprocess command to perform list specific operations
String CommandParser::preProcessListCommand(String listName, String commandList) {
  if (!commandList.startsWith("{") || commandList.lastIndexOf("}") != (int)commandList.length() - 1) {
    return "ERROR:Add valid json object with {}";
  }
  String json = commandList.substring(commandList.indexOf("{"), commandList.lastIndexOf("}")) + "}";
  json.trim();
  return json;
}

// Process list get from the db
String CommandParser::processGet(String listName, String filter) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, filter);
  if (error) {
    return "ERROR: Invalid filter->" + filter;
  }
  int count = readProcessor->getRecordCount(listName);
  if (count == -1) {
    return "ERROR: Error reading list->" + listName;
  }

  JsonDocument resultDocument;
  int total = readProcessor->getRecords(listName, filter, &resultDocument, maxRecords);
  if (total == -1) {
    return "ERROR: Could not read list";
  }
  serializeJsonPretty(resultDocument, Serial);
  Serial.println("");
  int resCount = total;
  if(total > maxRecords) {
     resCount = maxRecords;
  }
  return String(resCount) +"/" + String(total) + " Records Retrieved [max records set : " + String(maxRecords) + " bytes, max single record size set : " + String(maxRecordSize) + "bytes ]" + cacheTag(listName);
}
// Process list count from the db
String CommandParser::processGetCount(String listName) {
  int status = readProcessor->getRecordCount(listName);
  if (status == -1) {
    return "ERROR: Could not read list";
  }
  return "Total Count -> " + String(status) + " [max records set : " + String(maxRecords) + ", max single record size set : " + String(maxRecordSize) + " ]" + cacheTag(listName);
}
// Tells whether a result came from the memory copy of the list
String CommandParser::cacheTag(String listName) {
  if (cacheManager != NULL && cacheManager->isCached(listName)) {
    return " [cached]";
  }
  return "";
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
// Process list delete from the db
String CommandParser::processDelete(String listName, String filter) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, filter);
  if (error) {
    return "ERROR: Invalid filter->" + filter;
  }

  int status = writeProcessor->deleteRecords(listName, filter);
  if (status == -1) {
    return "ERROR: Could not delete records";
  }
  return "Results Deleted Count [" + String(status) +   "]";
}
// Process list update in the db
String CommandParser::processSet(String listName, String updateCommand) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, updateCommand);
  if (error) {
    return "ERROR: Invalid updateCommand. Please pass valid JSON string->" + updateCommand;
  }

  JsonObject filter = doc["filter"];
  JsonObject updateObj = doc["updateObj"];
  if(filter.isNull() || updateObj.isNull()) {
    return "ERROR: Invalid updateCommand . Please pass filter and updateObj ->" + updateCommand;
  }
  String filterStr;
  serializeJson(filter, filterStr);
  int status = writeProcessor->updateRecords(listName, filterStr,&updateObj);
  if (status == -1) {
    return "ERROR: Could not update list";
  }
   return "Results Updated Count [" + String(status)  +  "]";
}
// Process list add element to the db
String CommandParser::processAdd(String listName, String json) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, json);
  if (error) {
    return "ERROR: Invalid json->" + json;
  }
  JsonObject jsonObj = doc.as<JsonObject>();

  bool status = writeProcessor->addRecord(listName, &jsonObj);
  if (status) {
    return "Successfully added to ->" + listName;
  } else {
    return "Failed to add into ->" + listName;
  }
}
// Process list addition in the db
String CommandParser::processCreate(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return "ERROR:1 to 12 alphanumeric , _ , - characters allowed only ->" + listName;
  }
  bool status = writeProcessor->createList(listName);
  if (status) {
    return "Successfully created ->" + listName;
  } else {
    return "Failed to create ->" + listName;
  }
}
// Process list deletion from the db
String CommandParser::processDelete(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return "ERROR:1 to 12 alphanumeric , _ , - characters allowed only ->" + listName;
  }
  bool status = writeProcessor->deleteList(listName);
  if (status) {
    return "Successfully deleted ->" + listName;
  } else {
    return "Failed to delete ->" + listName;
  }
}


// Sets the max records shown by the CLI
void CommandParser::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
}

// Sets the max record size shown by the CLI
// TBD: value is reported but not enforced yet
void CommandParser::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
}
