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
//QUARKDB>db.create("test", true)            compact list
//QUARKDB>db.test.add({"test" : 22})
//QUARKDB>db.test.find({"test" : 22})
//QUARKDB>db.delete("test")
//QUARKDB>db.exportList("test", "test.jsonl", false)
//QUARKDB>db.importList("test", "test.jsonl", false)
//QUARKDB>db.exportAll("quarkdb-export.dm")
//QUARKDB>db.importAll("quarkdb-export.dm")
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

CommandParser::CommandParser(byte mode) {
  this->fileMode = fileMode;
  this->chipSelect = chipSelect;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  this->maxListCount = __QUARKDB_MAX_LIST_COUNT__;
  this->readProcessor = NULL;
  this->writeProcessor = NULL;
  dbUtils = new DBUtils();
}

//Initialize
void CommandParser::init(DBReadProcessor* readProcessor, DBWriteProcessor* writeProcessor) {
  this->readProcessor = readProcessor;
  this->writeProcessor = writeProcessor;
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
      setMaxRecords(maxRecordsInt);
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
      setMaxRecordSize(maxRecordSizeInt);
      return " Successfully set";
    } else {
      return "ERROR:Invalid value";
    }
  }
  if (mainRefCommand.startsWith("set max_list_count=")) {
    String maxListCountIn = mainRefCommand.substring(mainRefCommand.indexOf("=") + 1);
    maxListCountIn.trim();
    if (dbUtils->isTokenDigit(maxListCountIn.c_str())) {
      setMaxListCount(atoi(maxListCountIn.c_str()));
      return " Successfully set to " + String(maxListCount);
    } else {
      return "ERROR:Invalid value";
    }
  }
  if (mainRefCommand.startsWith("show lists")) {
    return readProcessor->getListNames();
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
      return processCreateCommand(coreCmd);
    }
    if (tokenCount == 1 && dotCount == 1 && tokStr == "delete") {
      String fullCommand = sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      return processDeleteCommand(coreCmd);
    }
    if (tokenCount == 1 && dotCount == 1 && tokStr == "importList") {
      String fullCommand = sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      return processImportList(coreCmd);
    }
    if (tokenCount == 1 && dotCount == 1 && tokStr == "exportList") {
      String fullCommand = sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      return processExportList(coreCmd);
    }
    if (tokenCount == 1 && dotCount == 1 && tokStr == "exportAll") {
      String fullCommand = sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      return processExportAll(coreCmd);
    }
    if (tokenCount == 1 && dotCount == 1 && tokStr == "importAll") {
      String fullCommand = sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      return processImportAll(coreCmd);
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

// Splits the argument list of db.xxx(...) into values. Each argument is
// either a string in double quotes or a bare word such as true/false;
// quoted[i] tells which. Returns the argument count, or -1 on a syntax error.
int CommandParser::parseArguments(String command, String* values, bool* quoted, int maxArguments) {
  String argList = command.substring(command.indexOf("(") + 1, command.lastIndexOf(")"));
  argList.trim();
  int count = 0;
  unsigned int pos = 0;
  while (pos < argList.length()) {
    if (count == maxArguments) {
      return -1;
    }
    char c = argList[pos];
    if (c == '"') {
      int closing = argList.indexOf('"', pos + 1);
      if (closing < 0) {
        return -1;
      }
      values[count] = argList.substring(pos + 1, closing);
      quoted[count] = true;
      pos = closing + 1;
    } else {
      int comma = argList.indexOf(',', pos);
      unsigned int end = comma < 0 ? argList.length() : (unsigned int)comma;
      values[count] = argList.substring(pos, end);
      values[count].trim();
      quoted[count] = false;
      if (values[count].length() == 0) {
        return -1;
      }
      pos = end;
    }
    count++;
    // Only whitespace may follow, then a comma or the end
    while (pos < argList.length() && isspace((unsigned char)argList[pos])) {
      pos++;
    }
    if (pos < argList.length()) {
      if (argList[pos] != ',') {
        return -1;
      }
      pos++;
      while (pos < argList.length() && isspace((unsigned char)argList[pos])) {
        pos++;
      }
      if (pos == argList.length()) {
        return -1;
      }
    }
  }
  return count;
}

// Parses a bare true/false argument; returns an error message or ""
String CommandParser::parseBoolArgument(String value, bool* result) {
  value.toLowerCase();
  if (value == "true") {
    *result = true;
    return "";
  }
  if (value == "false") {
    *result = false;
    return "";
  }
  return "ERROR:Use true or false for the compact flag ->" + value;
}

// db.create("list") or db.create("list", true) for a compact list
String CommandParser::processCreateCommand(String command) {
  String values[2];
  bool quoted[2];
  int count = parseArguments(command, values, quoted, 2);
  if (count < 1 || !quoted[0]) {
    return "ERROR:Enclose list name in double quotes(\")";
  }
  String listName = values[0];
  listName.trim();
  if (listName.length() == 0) {
    return "ERROR:Empty List Name ->" + command;
  }
  if (count == 1) {
    return processCreate(listName, false);
  }
  if (quoted[1]) {
    return "ERROR:Use true or false for the compact flag ->" + values[1];
  }
  bool isCompact = false;
  String error = parseBoolArgument(values[1], &isCompact);
  if (error != "") {
    return error;
  }
  return processCreate(listName, isCompact);
}

// db.delete("list")
String CommandParser::processDeleteCommand(String command) {
  String values[1];
  bool quoted[1];
  int count = parseArguments(command, values, quoted, 1);
  if (count < 1 || !quoted[0]) {
    return "ERROR:Enclose list name in double quotes(\")";
  }
  String listName = values[0];
  listName.trim();
  if (listName.length() == 0) {
    return "ERROR:Empty List Name ->" + command;
  }
  return processDelete(listName);
}

// db.importList("list", "file", true|false)
String CommandParser::processImportList(String command) {
  String values[3];
  bool quoted[3];
  int count = parseArguments(command, values, quoted, 3);
  if (count < 2 || !quoted[0] || !quoted[1]) {
    return "ERROR:Use db.importList(\"listName\", \"filePath\", true|false)";
  }
  bool isCompact = false;
  if (count == 3) {
    if (quoted[2]) {
      return "ERROR:Use true or false for the compact flag ->" + values[2];
    }
    String error = parseBoolArgument(values[2], &isCompact);
    if (error != "") {
      return error;
    }
  }
  String listName = values[0];
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return "ERROR:1 to 12 alphanumeric , _ , - characters allowed only ->" + listName;
  }
  int records = writeProcessor->importList(listName, values[1], isCompact);
  if (records < 0) {
    return "Failed to import ->" + listName;
  }
  return "Successfully imported " + String(records) + " records ->" + listName;
}

// db.exportList("list", "file", true|false)
String CommandParser::processExportList(String command) {
  String values[3];
  bool quoted[3];
  int count = parseArguments(command, values, quoted, 3);
  if (count < 2 || !quoted[0] || !quoted[1]) {
    return "ERROR:Use db.exportList(\"listName\", \"filePath\", true|false)";
  }
  bool isCompact = false;
  if (count == 3) {
    if (quoted[2]) {
      return "ERROR:Use true or false for the compact flag ->" + values[2];
    }
    String error = parseBoolArgument(values[2], &isCompact);
    if (error != "") {
      return error;
    }
  }
  String listName = values[0];
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return "ERROR:1 to 12 alphanumeric , _ , - characters allowed only ->" + listName;
  }
  int records = readProcessor->exportList(listName, values[1], isCompact);
  if (records < 0) {
    return "Failed to export ->" + listName;
  }
  return "Successfully exported " + String(records) + " records ->" + listName;
}

// db.exportAll("file")
String CommandParser::processExportAll(String command) {
  String values[1];
  bool quoted[1];
  int count = parseArguments(command, values, quoted, 1);
  if (count < 1 || !quoted[0]) {
    return "ERROR:Use db.exportAll(\"filePath\")";
  }
  int lists = readProcessor->exportAll(values[0]);
  if (lists < 0) {
    return "Failed to export all lists ->" + values[0];
  }
  return "Successfully exported " + String(lists) + " lists ->" + values[0];
}

// db.importAll("file")
String CommandParser::processImportAll(String command) {
  String values[1];
  bool quoted[1];
  int count = parseArguments(command, values, quoted, 1);
  if (count < 1 || !quoted[0]) {
    return "ERROR:Use db.importAll(\"filePath\")";
  }
  int lists = writeProcessor->importAll(values[0]);
  if (lists < 0) {
    return "Failed to import all lists ->" + values[0];
  }
  return "Successfully imported " + String(lists) + " lists ->" + values[0];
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
  return String(resCount) +"/" + String(total) + " Records Retrieved [max records set : " + String(maxRecords) + " bytes, max single record size set : " + String(maxRecordSize) + "bytes ]";
}
// Process list count from the db
String CommandParser::processGetCount(String listName) {
  int status = readProcessor->getRecordCount(listName);
  if (status == -1) {
    return "ERROR: Could not read list";
  }
  return "Total Count -> " + String(status) + " [max records set : " + String(maxRecords) + ", max single record size set : " + String(maxRecordSize) + " ]";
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
String CommandParser::processCreate(String listName, bool isCompact) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return "ERROR:1 to 12 alphanumeric , _ , - characters allowed only ->" + listName;
  }
  bool status = writeProcessor->createList(listName, isCompact);
  if (status) {
    return "Successfully created ->" + listName + (isCompact ? " [compact]" : "");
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


// Sets the max records shown by the CLI; "set max_records=" passes it on
// to the processors as QuarkDB::setMaxRecords() does
void CommandParser::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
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
