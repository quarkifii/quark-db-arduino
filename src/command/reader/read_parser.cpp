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

// Read command implementation
// QUARKDB>db.test.find({"test" : 22})
// QUARKDB>db.test.find({"test" : 22}).aggregate("MAX" , "score")
// QUARKDB>db.test.find({}).aggregate("AVG" , "score").groupBy("location")
// QUARKDB>db.test.count()
#include "read_parser.h"
#include "../command_utils.h"
#include "../../reader/read_processor.h"
#include "../../aggregate/aggregate_processor.h"
#include "../../utils/db_utils.h"
#include "../../utils/memory_utils.h"
#include <ArduinoJson.h>

ReadCommandParser::ReadCommandParser() {
  this->maxRecords = __QUARKDB_MAX_RECORDS__;
  this->maxRecordSize = __QUARKDB_MAX_RECORD_SIZE__;
  this->dbUtils = new DBUtils();
  this->readProcessor = NULL;
  this->cacheManager = NULL;
}

ReadCommandParser::~ReadCommandParser() {
  delete dbUtils;
}

void ReadCommandParser::init(DBReadProcessor* readProcessor, DBCacheManager* cacheManager) {
  this->readProcessor = readProcessor;
  this->cacheManager = cacheManager;
}

// Process find(filter) with its optional .aggregate(..).groupBy(..) chain
String ReadCommandParser::processFind(String listName, String command) {
  String fullCommand = CommandUtils::sterilizeCommandPart(command);
  if (fullCommand != "") return fullCommand;
  int open = command.indexOf("(");
  int close = CommandUtils::findClosingParen(command, open);
  if (close < 0) {
    return "ERROR:Use valid command";
  }
  String commandList = command.substring(open + 1, close);
  commandList.trim();
  String json = CommandUtils::preProcessListCommand(commandList);
  if (json.startsWith("ERROR:")) {
    return json;
  }
  String chain = command.substring(close + 1);
  if (chain.startsWith(".range(")) {
    return processRangeChain(listName, json, chain);
  }
  chain.trim();
  if (chain.length() == 0) {
    return processGet(listName, json);
  }
  if (chain.startsWith(".range") || chain.startsWith(". ")) {
    return "ERROR:Use valid command";
  }
  return processAggregateChain(listName, json, chain);
}

// Parses .range(startTimeInMs, endTimeInMs[, order]) after find(..)
String ReadCommandParser::processRangeChain(String listName, String filter, String chain) {
  int open = chain.indexOf("(");
  int close = CommandUtils::findClosingParen(chain, open);
  if (close < 0) {
    return "ERROR:Use valid command";
  }
  String tail = chain.substring(close + 1);
  tail.trim();
  if (tail.length() > 0) {
    return "ERROR:Use valid command";
  }
  String rangeArgs = chain.substring(open + 1, close);
  String parts[3];
  int partCount = 0;
  int from = 0;
  while (partCount < 3) {
    int comma = rangeArgs.indexOf(",", from);
    parts[partCount] = comma < 0 ? rangeArgs.substring(from) : rangeArgs.substring(from, comma);
    parts[partCount].trim();
    partCount++;
    if (comma < 0) {
      break;
    }
    from = comma + 1;
    if (partCount == 3) {
      return "ERROR:range takes startTimeInMs, endTimeInMs and an optional order (1 or -1)";
    }
  }
  long long startTime = 0;
  long long endTime = 0;
  if (partCount < 2 || !dbUtils->parseTimestampText(parts[0].c_str(), &startTime) || !dbUtils->parseTimestampText(parts[1].c_str(), &endTime)) {
    return "ERROR:range takes startTimeInMs, endTimeInMs and an optional order (1 or -1)";
  }
  bool ascending = true;
  if (partCount == 3) {
    if (parts[2] == "-1") {
      ascending = false;
    } else if (parts[2] != "1") {
      return "ERROR:range order must be 1 (ascending) or -1 (descending) ->" + parts[2];
    }
  }
  return processGetRange(listName, filter, startTime, endTime, ascending);
}
// Parses .aggregate("MAX" , "age") optionally followed by .groupBy("location")
String ReadCommandParser::processAggregateChain(String listName, String filter, String chain) {
  const String aggregateUsage = "aggregate(\"MAX|MIN|SUM|AVG|COUNT\" , \"element\")";
  const String groupByUsage = "groupBy(\"element\")";
  if (!chain.startsWith(".aggregate")) {
    return "ERROR:Only ." + aggregateUsage + " or .range(startTimeInMs, endTimeInMs[, order]) can follow find(..) ->" + chain;
  }
  String rest = chain.substring(String(".aggregate").length());
  rest.trim();
  String aggregateArgs[2];
  int end = CommandUtils::parseQuotedCall(rest, aggregateArgs, 2);
  if (end < 0) {
    return "ERROR:Use " + aggregateUsage;
  }
  int aggregateType = DBAggregateProcessor::typeFromName(aggregateArgs[0]);
  if (aggregateType < 0) {
    return "ERROR:Invalid aggregate type ->" + aggregateArgs[0] + ". Use MAX, MIN, SUM, AVG or COUNT";
  }
  String element = aggregateArgs[1];
  element.trim();
  if (element.length() == 0) {
    return "ERROR:Empty aggregate element. Use " + aggregateUsage;
  }
  if (!DBMemoryUtils::validateJsonPath(element)) {
    return "ERROR:Aggregate element longer than " + String(__QUARKDB_MAX_JSON_PATH_LEN__) + " characters";
  }
  rest = rest.substring(end);
  rest.trim();
  if (rest.length() == 0) {
    return processAggregate(listName, filter, element, aggregateType);
  }
  if (!rest.startsWith(".groupBy")) {
    return "ERROR:Only ." + groupByUsage + " can follow aggregate(..) ->" + rest;
  }
  rest = rest.substring(String(".groupBy").length());
  rest.trim();
  String groupByArgs[1];
  end = CommandUtils::parseQuotedCall(rest, groupByArgs, 1);
  if (end < 0) {
    return "ERROR:Use " + groupByUsage;
  }
  String groupByElement = groupByArgs[0];
  groupByElement.trim();
  if (groupByElement.length() == 0) {
    return "ERROR:Empty group by element. Use " + groupByUsage;
  }
  if (!DBMemoryUtils::validateJsonPath(groupByElement)) {
    return "ERROR:Group by element longer than " + String(__QUARKDB_MAX_JSON_PATH_LEN__) + " characters";
  }
  rest = rest.substring(end);
  rest.trim();
  if (rest.length() > 0) {
    return "ERROR:Nothing can follow groupBy(..) ->" + rest;
  }
  return processAggregateByGroup(listName, filter, element, groupByElement, aggregateType);
}
// Process aggregate over the matching records, prints just the value
String ReadCommandParser::processAggregate(String listName, String filter, String element, int aggregateType) {
  double value = 0;
  int count = readProcessor->getAggregate(listName, filter, element, aggregateType, &value);
  if (count == -1) {
    return "ERROR: Error reading list->" + listName + " (see messages above)";
  }
  if (!DBAggregateProcessor::hasValue(aggregateType, count)) {
    return "No matching record with numeric element ->" + element;
  }
  return DBAggregateProcessor::formatNumber(value);
}
// Process aggregate per group, prints [{"group" : value , ...}]
String ReadCommandParser::processAggregateByGroup(String listName, String filter, String element, String groupByElement, int aggregateType) {
  JsonDocument resultDocument;
  int groupCount = readProcessor->getAggregateByGroup(listName, filter, element, groupByElement, aggregateType, &resultDocument);
  if (groupCount == -1) {
    return "ERROR: Error reading list->" + listName + " (see messages above)";
  }
  JsonDocument outputDocument;
  JsonArray output = outputDocument.to<JsonArray>();
  output.add(resultDocument.as<JsonObject>());
  String outputString;
  serializeJsonPretty(outputDocument, outputString);
  return outputString;
}
// Process list get from the db
String ReadCommandParser::processGet(String listName, String filter) {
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
  return recordsRetrievedMessage(total) + cacheTag(listName);
}
// Process list get within a time range from a timestamp list
String ReadCommandParser::processGetRange(String listName, String filter, long long startTime, long long endTime, bool ascending) {
  if (!readProcessor->isTimestampList(listName)) {
    return "ERROR: Not a timestamp list->" + listName;
  }
  JsonDocument resultDocument;
  int total = readProcessor->getRecordsInRange(listName, filter, startTime, endTime, ascending, &resultDocument, maxRecords);
  if (total == -1) {
    return "ERROR: Could not read list";
  }
  serializeJsonPretty(resultDocument, Serial);
  Serial.println("");
  return recordsRetrievedMessage(total) + cacheTag(listName);
}
// Summary line printed after the records of a find
String ReadCommandParser::recordsRetrievedMessage(int total) {
  int resCount = total;
  if(total > maxRecords) {
     resCount = maxRecords;
  }
  return String(resCount) +"/" + String(total) + " Records Retrieved [max records set : " + String(maxRecords) + " bytes, max single record size set : " + String(maxRecordSize) + "bytes ]";
}
// Tells whether a result came from the memory copy of the list
String ReadCommandParser::cacheTag(String listName) {
  if (cacheManager != NULL && cacheManager->isCached(listName)) {
    return " [cached]";
  }
  return "";
}
// Process list count from the db
String ReadCommandParser::processGetCount(String listName) {
  int status = readProcessor->getRecordCount(listName);
  if (status == -1) {
    return "ERROR: Could not read list";
  }
  return "Total Count -> " + String(status) + " [max records set : " + String(maxRecords) + ", max single record size set : " + String(maxRecordSize) + " ]" + cacheTag(listName);
}

// db.exportList("list", "file", true|false)
String ReadCommandParser::processExportList(String command) {
  String values[3];
  bool quoted[3];
  int count = CommandUtils::parseArguments(command, values, quoted, 3);
  if (count < 2 || !quoted[0] || !quoted[1]) {
    return "ERROR:Use db.exportList(\"listName\", \"filePath\", true|false)";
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
  int records = readProcessor->exportList(listName, values[1], isCompact);
  if (records < 0) {
    return "Failed to export ->" + listName;
  }
  return "Successfully exported " + String(records) + " records ->" + listName;
}

// db.exportAll("file")
String ReadCommandParser::processExportAll(String command) {
  String values[1];
  bool quoted[1];
  int count = CommandUtils::parseArguments(command, values, quoted, 1);
  if (count < 1 || !quoted[0]) {
    return "ERROR:Use db.exportAll(\"filePath\")";
  }
  int lists = readProcessor->exportAll(values[0]);
  if (lists < 0) {
    return "Failed to export all lists ->" + values[0];
  }
  return "Successfully exported " + String(lists) + " lists ->" + values[0];
}

// Sets the max records shown by find
void ReadCommandParser::setMaxRecords(int maxRecords) {
  this->maxRecords = maxRecords;
}

// Sets the max record size reported by find and count
void ReadCommandParser::setMaxRecordSize(int maxRecordSize) {
  this->maxRecordSize = maxRecordSize;
}
