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

// Write command implementation
// QUARKDB>db.create("test")
// QUARKDB>db.test.add({"test" : 22})
// QUARKDB>db.test.update({ "filter" : {"test" : 22} , "updateObj" : {"test" : 23} })
// QUARKDB>db.test.delete({"test" : 23})
// QUARKDB>db.delete("test")
#include "write_parser.h"
#include "../command_utils.h"
#include "../../writer/write_processor.h"
#include "../../utils/db_utils.h"
#include <ArduinoJson.h>

WriteCommandParser::WriteCommandParser() {
  dbUtils = new DBUtils();
  this->writeProcessor = NULL;
}

WriteCommandParser::~WriteCommandParser() {
  delete dbUtils;
}

void WriteCommandParser::init(DBWriteProcessor* writeProcessor) {
  this->writeProcessor = writeProcessor;
}

// Process list delete from the db
String WriteCommandParser::processDelete(String listName, String filter) {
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
String WriteCommandParser::processUpdate(String listName, String updateCommand) {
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
// Process list add element to the db. An array adds its objects best
// effort and reports how many were stored.
String WriteCommandParser::processAdd(String listName, String json) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, json);
  if (error) {
    return "ERROR: Invalid json->" + json;
  }
  if (doc.is<JsonArray>()) {
    JsonArray documents = doc.as<JsonArray>();
    int total = (int)documents.size();
    if (total == 0) {
      return "ERROR: Empty array->" + json;
    }
    int stored = writeProcessor->addRecords(listName, documents);
    if (stored <= 0) {
      return "Failed to add into ->" + listName;
    }
    return String(stored == total ? "Successfully" : "Partially") + " added " + String(stored) + "/" + String(total) + " to ->" + listName;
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
String WriteCommandParser::processCreate(String listName, bool isCompact) {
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
// Process timestamp list addition in the db
String WriteCommandParser::processCreateTimedList(String listName) {
  listName.trim();
  if (!dbUtils->validateListName(listName.c_str())) {
    return "ERROR:1 to 12 alphanumeric , _ , - characters allowed only ->" + listName;
  }
  bool status = writeProcessor->createTimedList(listName);
  if (status) {
    return "Successfully created ->" + listName + " [timestamp]";
  } else {
    return "Failed to create ->" + listName;
  }
}
// Process list deletion from the db
String WriteCommandParser::processDeleteList(String listName) {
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
// db.create("list") or db.create("list", true) for a compact list
String WriteCommandParser::processCreateCommand(String command) {
  String values[2];
  bool quoted[2];
  int count = CommandUtils::parseArguments(command, values, quoted, 2);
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
  String error = CommandUtils::parseBoolArgument(values[1], &isCompact);
  if (error != "") {
    return error;
  }
  return processCreate(listName, isCompact);
}
String WriteCommandParser::parseSingleListNameCommand(String command, String* listName) {
  String values[1];
  bool quoted[1];
  int count = CommandUtils::parseArguments(command, values, quoted, 1);
  if (count < 0) {
    return "ERROR:Use valid command";
  }
  if (count < 1 || !quoted[0]) {
    return "ERROR:Enclose list name in double quotes(\")";
  }
  *listName = values[0];
  listName->trim();
  if (listName->length() == 0) {
    return "ERROR:Empty List Name ->" + command;
  }
  return "";
}

// db.createTimedList("list")
String WriteCommandParser::processCreateTimedListCommand(String command) {
  String listName;
  String error = parseSingleListNameCommand(command, &listName);
  if (error != "") {
    return error;
  }
  return processCreateTimedList(listName);
}

// db.delete("list")
String WriteCommandParser::processDeleteCommand(String command) {
  String listName;
  String error = parseSingleListNameCommand(command, &listName);
  if (error != "") {
    return error;
  }
  return processDeleteList(listName);
}
// db.importList("list", "file", true|false)
String WriteCommandParser::processImportList(String command) {
  String values[3];
  bool quoted[3];
  int count = CommandUtils::parseArguments(command, values, quoted, 3);
  if (count < 2 || !quoted[0] || !quoted[1]) {
    return "ERROR:Use db.importList(\"listName\", \"filePath\", true|false)";
  }
  bool isCompact = false;
  if (count == 3) {
    if (quoted[2]) {
      return "ERROR:Use true or false for the compact flag ->" + values[2];
    }
    String error = CommandUtils::parseBoolArgument(values[2], &isCompact);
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
// db.importAll("file")
String WriteCommandParser::processImportAll(String command) {
  String values[1];
  bool quoted[1];
  int count = CommandUtils::parseArguments(command, values, quoted, 1);
  if (count < 1 || !quoted[0]) {
    return "ERROR:Use db.importAll(\"filePath\")";
  }
  int lists = writeProcessor->importAll(values[0]);
  if (lists < 0) {
    return "Failed to import all lists ->" + values[0];
  }
  return "Successfully imported " + String(lists) + " lists ->" + values[0];
}


