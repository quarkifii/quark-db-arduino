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

// Row ids implementation (see row_ids.h)
#include "row_ids.h"

DBRowIds::DBRowIds(DBWriteListener* listener, const String& listName, int maxRecordSize) {
  this->listener = listener;
  this->listName = listName;
  this->maxLength = maxRecordSize > 0 ? (size_t)maxRecordSize : 0;
  this->next = listener != NULL ? listener->nextRowId(listName) : 0;
  this->used = 0;
  this->complete = true;
}

bool DBRowIds::active() const {
  return next > 0;
}

bool DBRowIds::fits(size_t length) const {
  return maxLength == 0 || length <= maxLength;
}

String DBRowIds::withId(const String& json, long id) {
  String out = json.substring(0, json.length() - 1);
  if (out.length() > 1) {
    out += ",";
  }
  out += "\"" __QUARKDB_ROW_ID_KEY__ "\":" + String(id) + "}";
  return out;
}

long DBRowIds::idOf(JsonVariantConst record) {
  JsonVariantConst id = record[__QUARKDB_ROW_ID_KEY__];
  return id.is<long>() && id.as<long>() > 0 ? id.as<long>() : 0;
}

long DBRowIds::idOf(const String& json) {
  if (json.indexOf("\"" __QUARKDB_ROW_ID_KEY__ "\"") < 0) {
    return 0;
  }
  JsonDocument only;
  only[__QUARKDB_ROW_ID_KEY__] = true;
  JsonDocument record;
  if (deserializeJson(record, json, DeserializationOption::Filter(only))) {
    return 0;
  }
  return idOf(record.as<JsonVariantConst>());
}

JsonObject DBRowIds::userFields(JsonObject document, JsonDocument* holder) {
  if (document.isNull() || document[__QUARKDB_ROW_ID_KEY__].isUnbound()) {
    return document;
  }
  Serial.println("WARN:Field \"" __QUARKDB_ROW_ID_KEY__ "\" is reserved and was ignored");
  holder->set(document);
  holder->remove(__QUARKDB_ROW_ID_KEY__);
  return holder->as<JsonObject>();
}

JsonObject DBRowIds::newRecord(JsonObject document, JsonDocument* rows) {
  if (!active() || document.isNull()) {
    return document;
  }
  long id = next + used;
  if (!fits(measureJson(document) + String(id).length() + 8)) {
    return document;
  }
  if (!rows->is<JsonArray>()) {
    rows->to<JsonArray>();
  }
  JsonObject row = rows->add<JsonObject>();
  row.set(document);
  row[__QUARKDB_ROW_ID_KEY__] = id;
  if (rows->overflowed()) {
    Serial.println("ERROR:Not enough free memory to number the record ->" + listName);
    return JsonObject();
  }
  used++;
  return row;
}

String DBRowIds::newRecord(const String& json) {
  if (!active()) {
    return json;
  }
  String out = withId(json, next + used);
  if (!fits(out.length())) {
    return json;
  }
  used++;
  return out;
}

String DBRowIds::replacement(const String& json, long id) {
  if (id <= 0) {
    return newRecord(json);
  }
  String out = withId(json, id);
  if (!fits(out.length())) {
    complete = false;
    return json;
  }
  return out;
}

String DBRowIds::untouched(const String& json, long id) {
  if (id > 0 || !active()) {
    return json;
  }
  complete = false;
  return newRecord(json);
}

void DBRowIds::matched(long id) {
  if (id <= 0) {
    complete = false;
  } else if (active()) {
    if (ids.length() > 0) {
      ids += ",";
    }
    ids += String(id);
  }
}

void DBRowIds::commit() {
  if (active() && used > 0) {
    listener->useRowIds(listName, used);
  }
  used = 0;
}

String DBRowIds::selector() const {
  if (!active() || !complete || ids.length() == 0) {
    return "";
  }
  return "{\"" __QUARKDB_ROW_ID_KEY__ "\":{\"$in\":[" + ids + "]}}";
}
