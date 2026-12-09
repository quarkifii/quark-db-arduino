// The MIT License (MIT)
//
// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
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

// Tests for DBUtils validation helpers.
#include <gtest/gtest.h>

#include <ArduinoJson.h>
#include <utils/db_utils.h>

TEST(DBUtils, ValidateListNameAcceptsAllowedCharacters) {
  DBUtils u;
  EXPECT_TRUE(u.validateListName("abc"));
  EXPECT_TRUE(u.validateListName("ABC123"));
  EXPECT_TRUE(u.validateListName("snake_case"));
  EXPECT_TRUE(u.validateListName("kebab-case"));
  EXPECT_TRUE(u.validateListName("9"));
  EXPECT_TRUE(u.validateListName("abcdefghijkl"));     // 12, the maximum
}

TEST(DBUtils, ValidateListNameRejectsNamesLongerThan12) {
  DBUtils u;
  EXPECT_FALSE(u.validateListName("abcdefghijklm"));   // 13
  EXPECT_FALSE(u.validateListName("a_very_long_list_name"));
}

TEST(DBUtils, ValidateListNameRejectsEmptyAndSpecialCharacters) {
  DBUtils u;
  EXPECT_FALSE(u.validateListName(""));
  EXPECT_FALSE(u.validateListName(" "));
  EXPECT_FALSE(u.validateListName("a b"));
  EXPECT_FALSE(u.validateListName("a/b"));
  EXPECT_FALSE(u.validateListName("a.b"));
  EXPECT_FALSE(u.validateListName("a\"b"));
  EXPECT_FALSE(u.validateListName(".."));
}

TEST(DBUtils, IsTokenDigit) {
  DBUtils u;
  EXPECT_TRUE(u.isTokenDigit("0"));
  EXPECT_TRUE(u.isTokenDigit("123456"));
  EXPECT_FALSE(u.isTokenDigit(""));
  EXPECT_FALSE(u.isTokenDigit("-1"));
  EXPECT_FALSE(u.isTokenDigit("1.5"));
  EXPECT_FALSE(u.isTokenDigit("12a"));
  EXPECT_FALSE(u.isTokenDigit(" 1"));
}

// ------------------------------------------------- timestamp helpers ------

namespace {
JsonDocument parse(const char* json) {
  JsonDocument doc;
  EXPECT_FALSE(deserializeJson(doc, json)) << json;
  return doc;
}
}  // namespace

TEST(DBUtils, GetTimestampAcceptsNonNegativeIntegersUpToMax) {
  DBUtils u;
  long long ts = -1;
  EXPECT_TRUE(u.getTimestamp(parse(R"({"_ts":0})")["_ts"], &ts));
  EXPECT_EQ(ts, 0);
  EXPECT_TRUE(u.getTimestamp(parse(R"({"_ts":1793640967000})")["_ts"], &ts));
  EXPECT_EQ(ts, 1793640967000LL);
  EXPECT_TRUE(u.getTimestamp(parse(R"({"_ts":9007199254740991})")["_ts"], &ts));
  EXPECT_EQ(ts, 9007199254740991LL);
}

TEST(DBUtils, GetTimestampRejectsInvalidValues) {
  DBUtils u;
  long long ts = 123;
  const char* invalid[] = {
      R"({"x":1})",                       // missing
      R"({"_ts":null})",
      R"({"_ts":-1})",
      R"({"_ts":1.0})",                   // float, even when integral
      R"({"_ts":1793640967000.5})",
      R"({"_ts":1.793640967e12})",
      R"({"_ts":"1793640967000"})",
      R"({"_ts":true})",
      R"({"_ts":false})",
      R"({"_ts":[1]})",
      R"({"_ts":{"v":1}})",
      R"({"_ts":9007199254740992})",      // 2^53
      R"({"_ts":9223372036854775807})",   // LLONG_MAX
      R"({"_ts":18446744073709551615})",  // ULLONG_MAX
      R"({"_ts":99999999999999999999})",  // overflows to float
  };
  for (const char* json : invalid) {
    EXPECT_FALSE(u.getTimestamp(parse(json)["_ts"], &ts)) << json;
    EXPECT_EQ(ts, 123) << json;  // untouched on failure
  }
}

TEST(DBUtils, GetLineTimestampFastPath) {
  DBUtils u;
  long long ts = 0;
  EXPECT_TRUE(u.getLineTimestamp("{\"_ts\":1793640967000,\"id\":\"a\"}", &ts));
  EXPECT_EQ(ts, 1793640967000LL);
  EXPECT_TRUE(u.getLineTimestamp("{\"_ts\":0,\"v\":1}", &ts));
  EXPECT_EQ(ts, 0);
  EXPECT_TRUE(u.getLineTimestamp("{\"_ts\":9007199254740991,\"v\":1}", &ts));
  EXPECT_EQ(ts, 9007199254740991LL);
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":9007199254740992,\"v\":1}", &ts));
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":99999999999999999999,\"id\":\"a\"}", &ts));
}

TEST(DBUtils, GetLineTimestampNeedsAnotherField) {
  DBUtils u;
  long long ts = 123;
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":1793640967000}", &ts));   // fast path
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":0}", &ts));
  EXPECT_FALSE(u.getLineTimestamp("{ \"_ts\" : 42 }", &ts));           // full parse
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\": 7}", &ts));
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":1793640967000}garbage", &ts));
  EXPECT_EQ(ts, 123);
  EXPECT_TRUE(u.getLineTimestamp("{\"_ts\":1793640967000,\"x\":null}", &ts));  // any other field counts
  EXPECT_EQ(ts, 1793640967000LL);
  EXPECT_TRUE(u.getLineTimestamp("{\"x\":1,\"_ts\":5}", &ts));
  EXPECT_EQ(ts, 5);
}

TEST(DBUtils, GetLineTimestampFallsBackToFullParse) {
  DBUtils u;
  long long ts = 0;
  EXPECT_TRUE(u.getLineTimestamp("{\"id\":\"a\",\"_ts\":1793640967000}", &ts));
  EXPECT_EQ(ts, 1793640967000LL);
  EXPECT_TRUE(u.getLineTimestamp("{ \"_ts\" : 42 , \"v\" : 1 }", &ts));
  EXPECT_EQ(ts, 42);
  EXPECT_TRUE(u.getLineTimestamp("{\"_ts\": 7, \"v\": 1}", &ts));
  EXPECT_EQ(ts, 7);
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":-1}", &ts));
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":1.5}", &ts));
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":\"1\"}", &ts));
  EXPECT_FALSE(u.getLineTimestamp("{\"_ts\":1", &ts));  // torn line
  EXPECT_FALSE(u.getLineTimestamp("{\"id\":\"a\"}", &ts));
  EXPECT_FALSE(u.getLineTimestamp("", &ts));
  EXPECT_FALSE(u.getLineTimestamp("not json", &ts));
  EXPECT_FALSE(u.getLineTimestamp("{\"_tsx\":1}", &ts));
  EXPECT_FALSE(u.getLineTimestamp("{\"nested\":{\"_ts\":1}}", &ts));
}

TEST(DBUtils, SerializeTimestampRecordPutsTimestampFirst) {
  DBUtils u;
  String out;
  JsonDocument doc = parse(R"({"id":"a","v":{"x":[1,2]},"_ts":5,"flag":true})");
  u.serializeTimestampRecord(doc.as<JsonObject>(), 1793640967000LL, out);
  EXPECT_EQ(out, "{\"_ts\":1793640967000,\"id\":\"a\",\"v\":{\"x\":[1,2]},\"flag\":true}");
  JsonDocument one = parse(R"({"v":1,"_ts":5})");
  u.serializeTimestampRecord(one.as<JsonObject>(), 5, out);
  EXPECT_EQ(out, "{\"_ts\":5,\"v\":1}");
  long long ts = 0;
  EXPECT_TRUE(u.getLineTimestamp(out, &ts));
  EXPECT_EQ(ts, 5);
}

TEST(DBUtils, ParseTimestampText) {
  DBUtils u;
  long long ts = 0;
  EXPECT_TRUE(u.parseTimestampText("1793640967000", &ts));
  EXPECT_EQ(ts, 1793640967000LL);
  EXPECT_TRUE(u.parseTimestampText("0", &ts));
  EXPECT_EQ(ts, 0);
  EXPECT_TRUE(u.parseTimestampText("-1", &ts));
  EXPECT_EQ(ts, -1);
  EXPECT_TRUE(u.parseTimestampText("9223372036854775807", &ts));
  EXPECT_EQ(ts, 9223372036854775807LL);
  EXPECT_FALSE(u.parseTimestampText("9223372036854775808", &ts));
  EXPECT_FALSE(u.parseTimestampText("", &ts));
  EXPECT_FALSE(u.parseTimestampText("-", &ts));
  EXPECT_FALSE(u.parseTimestampText("1.5", &ts));
  EXPECT_FALSE(u.parseTimestampText("1e3", &ts));
  EXPECT_FALSE(u.parseTimestampText(" 1", &ts));
  EXPECT_FALSE(u.parseTimestampText("1 ", &ts));
  EXPECT_FALSE(u.parseTimestampText("+1", &ts));
  EXPECT_FALSE(u.parseTimestampText("abc", &ts));
  EXPECT_FALSE(u.parseTimestampText(NULL, &ts));
}

TEST(DBUtils, TimestampMarkerFileNameFitsSpiffsLimit) {
  DBUtils u;
  EXPECT_EQ(u.getTimestampMarkerFileName("abcdefghijkl"), "/__quarkdb__/abcdefghijkl.ts");
  EXPECT_LE(u.getTimestampMarkerFileName("abcdefghijkl").length(), 31u);
}
