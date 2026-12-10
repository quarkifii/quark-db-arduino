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

// Aggregate implementation
#include "aggregate_processor.h"
#include "../utils/db_utils.h"
#include "../utils/memory_utils.h"
#include <ArduinoJson.h>
#include <climits>
#include <cmath>
#include <new>

// Largest magnitude that is still an exact integer in a double (2^53)
#define __QUARKDB_MAX_EXACT_INTEGER__ 9007199254740992.0
// Values at or above this are left unrounded: value * 100 would no longer
// be an exact integer, so two decimals have no meaning there
#define __QUARKDB_MAX_ROUNDABLE__ (__QUARKDB_MAX_EXACT_INTEGER__ / 100.0)

// ---------------------------------------------------------- groups ------

DBAggregateGroups::DBAggregateGroups() {
  head = NULL;
  tail = NULL;
  groupCount = 0;
  allocationFailed = false;
}

DBAggregateGroups::~DBAggregateGroups() {
  clear();
}

void DBAggregateGroups::clear() {
  DBAggregateGroup* group = head;
  while (group != NULL) {
    DBAggregateGroup* next = group->next;
    delete group;
    group = next;
  }
  head = NULL;
  tail = NULL;
  groupCount = 0;
  allocationFailed = false;
}

DBAggregateGroup* DBAggregateGroups::find(const String& key) {
  for (DBAggregateGroup* group = head; group != NULL; group = group->next) {
    if (group->key == key) {
      return group;
    }
  }
  return NULL;
}

// Appends a new empty group. Refuses (returns NULL and remembers it) when
// the heap has no room for another group, so the caller can abort with an
// error instead of draining the heap and rebooting the board
DBAggregateGroup* DBAggregateGroups::add(const String& key) {
  // The node plus the key's own buffer, which String allocates on the heap
  size_t bytes = sizeof(DBAggregateGroup) + key.length() + 1;
  if (!DBMemoryUtils::hasHeapRoom(bytes)) {
    allocationFailed = true;
    return NULL;
  }
  DBAggregateGroup* group = new (std::nothrow) DBAggregateGroup();
  if (group == NULL) {
    allocationFailed = true;
    return NULL;
  }
  group->key = key;
  group->count = 0;
  group->sum = 0;
  group->min = 0;
  group->max = 0;
  group->next = NULL;
  if (tail == NULL) {
    head = group;
  } else {
    tail->next = group;
  }
  tail = group;
  groupCount++;
  return group;
}

DBAggregateGroup* DBAggregateGroups::first() {
  return head;
}

int DBAggregateGroups::size() {
  return groupCount;
}

bool DBAggregateGroups::outOfMemory() {
  return allocationFailed;
}

// ------------------------------------------------------- processor ------

DBAggregateProcessor::DBAggregateProcessor() {
  dbUtils = new DBUtils();
}

DBAggregateProcessor::~DBAggregateProcessor() {
  delete dbUtils;
}

bool DBAggregateProcessor::isValidType(int aggregateType) {
  return aggregateType >= QUARKDB_AGGREGATE_MAX && aggregateType <= QUARKDB_AGGREGATE_COUNT;
}

// Maps the CLI name ("MAX", "min", " Avg ") to the aggregate type, -1 if unknown
int DBAggregateProcessor::typeFromName(String name) {
  name.trim();
  name.toUpperCase();
  if (name == "MAX") return QUARKDB_AGGREGATE_MAX;
  if (name == "MIN") return QUARKDB_AGGREGATE_MIN;
  if (name == "SUM") return QUARKDB_AGGREGATE_SUM;
  if (name == "AVG") return QUARKDB_AGGREGATE_AVG;
  if (name == "COUNT") return QUARKDB_AGGREGATE_COUNT;
  return -1;
}

String DBAggregateProcessor::typeName(int aggregateType) {
  switch (aggregateType) {
    case QUARKDB_AGGREGATE_MAX: return "MAX";
    case QUARKDB_AGGREGATE_MIN: return "MIN";
    case QUARKDB_AGGREGATE_SUM: return "SUM";
    case QUARKDB_AGGREGATE_AVG: return "AVG";
    case QUARKDB_AGGREGATE_COUNT: return "COUNT";
    default: return "";
  }
}

// Whether an aggregate over `count` contributing documents has a value.
// SUM and COUNT of nothing are 0; MAX, MIN and AVG of nothing are undefined.
bool DBAggregateProcessor::hasValue(int aggregateType, int count) {
  if (count > 0) {
    return true;
  }
  return aggregateType == QUARKDB_AGGREGATE_SUM || aggregateType == QUARKDB_AGGREGATE_COUNT;
}

// True when the value has no fractional part and is exactly representable,
// so it can be reported as an integer ({"BLR":43} rather than {"BLR":43.0})
bool DBAggregateProcessor::isIntegral(double value) {
  if (std::isnan(value) || std::isinf(value)) {
    return false;
  }
  return value == std::floor(value) && std::fabs(value) < __QUARKDB_MAX_EXACT_INTEGER__;
}

// Rounds to two decimal places (half away from zero), which is how every
// aggregate value is reported. This also removes the single precision noise
// that float records pick up when they are summed (126.0000019 -> 126).
double DBAggregateProcessor::roundValue(double value) {
  if (std::isnan(value) || std::isinf(value) || std::fabs(value) >= __QUARKDB_MAX_ROUNDABLE__) {
    return value;
  }
  return std::round(value * 100.0) / 100.0;
}

// Decimal digits of a non negative whole number, without relying on the
// core's String(long long) support
static String formatWhole(long long number) {
  String digits = "";
  do {
    digits = String((char)('0' + (int)(number % 10))) + digits;
    number /= 10;
  } while (number > 0);
  return digits;
}

// Formats a value for the CLI with two decimals, "23.10" or "4.43", and no
// decimals at all when they would be ".00": "23" rather than "23.00"
String DBAggregateProcessor::formatNumber(double value) {
  double rounded = roundValue(value);
  if (!isIntegral(rounded) && std::fabs(rounded) < __QUARKDB_MAX_ROUNDABLE__) {
    long long cents = (long long)std::round(rounded * 100.0);
    String formatted = cents < 0 ? "-" : "";
    if (cents < 0) {
      cents = -cents;
    }
    formatted += formatWhole(cents / 100);
    formatted += ".";
    if (cents % 100 < 10) {
      formatted += "0";
    }
    formatted += formatWhole(cents % 100);
    return formatted;
  }
  // Whole numbers and values too large to round: as ArduinoJson prints them
  JsonDocument numberDocument;
  if (isIntegral(rounded)) {
    numberDocument.set((long long)rounded);
  } else {
    numberDocument.set(rounded);
  }
  String formatted;
  serializeJson(numberDocument, formatted);
  return formatted;
}

// Converts the group by value into the key of its group. Only scalars can
// be keys: strings as they are, numbers and booleans as their json text.
// Objects, arrays and missing (null) values make the document skip.
bool DBAggregateProcessor::groupKey(JsonVariant value, String* key) {
  if (value.isNull() || value.is<JsonObject>() || value.is<JsonArray>()) {
    return false;
  }
  if (value.is<const char*>()) {
    *key = String(value.as<const char*>());
    return true;
  }
  // Numbers and booleans: same text as in the document, e.g. 23, 2.5, true
  *key = value.as<String>();
  return true;
}

// Adds one matching document to its group. Returns true when the document
// contributed; a document is skipped when the aggregate element is missing
// (or null), when it is not a number for MAX/MIN/SUM/AVG, or when the group
// by element is missing or not a scalar. COUNT accepts any non-null value.
bool DBAggregateProcessor::accumulate(JsonVariant document, const String& aggregateElement, const String& groupByElement, int aggregateType, DBAggregateGroups* groups) {
  JsonVariant element = dbUtils->navigateJsonPath(document, aggregateElement.c_str());
  if (element.isNull()) {
    return false;
  }
  // is<float>() is true for both integer and floating point json numbers
  bool numeric = element.is<float>();
  if (aggregateType != QUARKDB_AGGREGATE_COUNT && !numeric) {
    return false;
  }
  String key = "";
  if (groupByElement.length() > 0) {
    JsonVariant groupValue = dbUtils->navigateJsonPath(document, groupByElement.c_str());
    if (!groupKey(groupValue, &key)) {
      return false;
    }
  }
  DBAggregateGroup* group = groups->find(key);
  if (group == NULL) {
    group = groups->add(key);
    if (group == NULL) {
      return false;
    }
  }
  double number = numeric ? element.as<double>() : 0;
  if (group->count == 0) {
    group->min = number;
    group->max = number;
  } else {
    if (number < group->min) group->min = number;
    if (number > group->max) group->max = number;
  }
  group->sum += number;
  group->count++;
  return true;
}

// The aggregate of a group, 0 for an empty or missing group
double DBAggregateProcessor::value(DBAggregateGroup* group, int aggregateType) {
  if (group == NULL || group->count == 0) {
    return 0;
  }
  switch (aggregateType) {
    case QUARKDB_AGGREGATE_MAX: return group->max;
    case QUARKDB_AGGREGATE_MIN: return group->min;
    case QUARKDB_AGGREGATE_SUM: return group->sum;
    case QUARKDB_AGGREGATE_AVG: return group->sum / group->count;
    case QUARKDB_AGGREGATE_COUNT: return group->count;
    default: return 0;
  }
}
