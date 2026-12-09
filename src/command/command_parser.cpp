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
//QUARKDB>db.test.add({"test" : 22})
//QUARKDB>db.test.find({"test" : 22})
//QUARKDB>db.test.find({"test" : 22}).aggregate("MAX" , "score")
//QUARKDB>db.test.find({}).aggregate("AVG" , "score").groupBy("location")
//QUARKDB>db.delete("test")
// Read commands (find, count) are handled by reader/read_parser.cpp and
// write commands (create, add, update, delete) by writer/write_parser.cpp
#include "command_parser.h"
#include "command_utils.h"
#include "reader/read_parser.h"
#include "writer/write_parser.h"
#include "../reader/read_processor.h"
#include "../writer/write_processor.h"
#include "../utils/db_utils.h"
#include <ArduinoJson.h>

CommandParser::CommandParser(byte mode) {
  this->fileMode = mode;
  this->chipSelect = 0;
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  this->readProcessor = NULL;
  this->writeProcessor = NULL;
  dbUtils = new DBUtils();
  readParser = new ReadCommandParser();
  writeParser = new WriteCommandParser();
}

//Initialize
void CommandParser::init(DBReadProcessor* readProcessor, DBWriteProcessor* writeProcessor) {
  this->readProcessor = readProcessor;
  this->writeProcessor = writeProcessor;
  readParser->init(readProcessor);
  writeParser->init(writeProcessor);
}

// set max_records=.. and set max_record_size=..
String CommandParser::processSetting(String mainRefCommand) {
  String value = mainRefCommand.substring(mainRefCommand.indexOf("=") + 1);
  value.trim();
  if (!dbUtils->isTokenDigit(value.c_str())) {
    return "ERROR:Invalid value";
  }
  if (mainRefCommand.startsWith("set max_records=")) {
    setMaxRecords(atoi(value.c_str()));
  } else {
    setMaxRecordSize(atoi(value.c_str()));
  }
  return " Successfully set";
}

//Process command to parse out different types of commands
String CommandParser::processCommand(String cmd) {
  String coreCmd = cmd.substring(8);
  String mainCommand = coreCmd.substring(0,coreCmd.indexOf("("));
  String mainRefCommand = String(coreCmd);
  mainRefCommand.trim();
  if (mainRefCommand.startsWith("set max_records=") || mainRefCommand.startsWith("set max_record_size=")) {
    return processSetting(mainRefCommand);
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
    if (tokenCount == 1 && dotCount == 1 && (tokStr == "create" || tokStr == "delete")) {
      String fullCommand = CommandUtils::sterilizeCommandPart(coreCmd);
      if(fullCommand != "") return fullCommand;
      String lName = CommandUtils::preProcessCommand(coreCmd);
      if (lName.startsWith("ERROR:")) {
        return lName;
      }
      return tokStr == "create" ? writeParser->processCreate(lName) : writeParser->processDeleteList(lName);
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
  String json = CommandUtils::preProcessListCommand(commandList);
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

// Sets the max records shown by the CLI
void CommandParser::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
  readParser->setMaxRecords(maxRecords);
}

// Sets the max record size shown by the CLI
// TBD: value is reported but not enforced yet
void CommandParser::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
  readParser->setMaxRecordSize(maxRecordSize);
}
