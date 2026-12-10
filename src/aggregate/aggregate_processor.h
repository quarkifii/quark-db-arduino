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

// Aggregate interface: MAX, MIN, SUM, AVG and COUNT over a json path of the
// documents matching a selector, optionally grouped by another json path
#ifndef QUARK_DB_AGGREGATE_H
#define QUARK_DB_AGGREGATE_H
#include <Arduino.h>
#include <ArduinoJson.h>
#include "../utils/db_utils.h"

// Aggregate types accepted by getAggregate() / getAggregateByGroup() and
// the CLI aggregate("MAX" , "age") command
enum QuarkDBAggregateType {
  QUARKDB_AGGREGATE_MAX = 1,
  QUARKDB_AGGREGATE_MIN = 2,
  QUARKDB_AGGREGATE_SUM = 3,
  QUARKDB_AGGREGATE_AVG = 4,
  QUARKDB_AGGREGATE_COUNT = 5
};

// Short names so sketches can write quarkDB.getAggregate(..., MAX).
// Function-like macros such as MAX(a,b) from a core header do not clash
// with these (a macro only expands when followed by "("). A sketch that
// defines MAX etc. as plain macros or globals should use the QUARKDB_
// names above instead.
enum QuarkDBAggregateShortName {
  MAX = QUARKDB_AGGREGATE_MAX,
  MIN = QUARKDB_AGGREGATE_MIN,
  SUM = QUARKDB_AGGREGATE_SUM,
  AVG = QUARKDB_AGGREGATE_AVG,
  COUNT = QUARKDB_AGGREGATE_COUNT
};

// Running totals of one group. Every aggregate type is derived from these so
// a list is read only once whatever the type.
struct DBAggregateGroup {
  String key;
  int count;
  double sum;
  double min;
  double max;
  DBAggregateGroup* next;
};

// Groups in first-seen order. An aggregate without groupBy uses a single
// group with an empty key.
class DBAggregateGroups {
  private:
    DBAggregateGroup* head;
    DBAggregateGroup* tail;
    int groupCount;
    bool allocationFailed;
  public:
    DBAggregateGroups();
    ~DBAggregateGroups();
    DBAggregateGroup* find(const String& key);
    DBAggregateGroup* add(const String& key);
    DBAggregateGroup* first();
    int size();
    bool outOfMemory();
    void clear();
};

class DBAggregateProcessor {
  private:
    DBUtils* dbUtils;
    bool groupKey(JsonVariant value, String* key);
  public:
    DBAggregateProcessor();
    ~DBAggregateProcessor();
    static bool isValidType(int aggregateType);
    static int typeFromName(String name);
    static String typeName(int aggregateType);
    static bool hasValue(int aggregateType, int count);
    static bool isIntegral(double value);
    static double roundValue(double value);
    static String formatNumber(double value);
    bool accumulate(JsonVariant document, const String& aggregateElement, const String& groupByElement, int aggregateType, DBAggregateGroups* groups);
    double value(DBAggregateGroup* group, int aggregateType);
};

#endif
