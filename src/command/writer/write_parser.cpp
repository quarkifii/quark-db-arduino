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
#include "../../writer/write_processor.h"
#include "../../utils/db_utils.h"
#include <ArduinoJson.h>

WriteCommandParser::WriteCommandParser() {
  dbUtils = new DBUtils();
  this->writeProcessor = NULL;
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
// Process list add element to the db
String WriteCommandParser::processAdd(String listName, String json) {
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
String WriteCommandParser::processCreate(String listName) {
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


