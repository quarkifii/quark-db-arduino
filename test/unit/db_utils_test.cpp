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

// Tests for DBUtils validation helpers and json path navigation.
#include <gtest/gtest.h>

#include <ArduinoJson.h>
#include <utils/db_utils.h>

#include <string>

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

TEST(DBUtils, NormalizeFilePathAddsLeadingSlashAndTrims) {
  DBUtils u;
  EXPECT_EQ(u.normalizeFilePath("backup.dm"), "/backup.dm");
  EXPECT_EQ(u.normalizeFilePath("/backup.dm"), "/backup.dm");
  EXPECT_EQ(u.normalizeFilePath("  data/out.jsonl "), "/data/out.jsonl");
}

TEST(DBUtils, NormalizeFilePathRejectsUnusablePaths) {
  DBUtils u;
  EXPECT_EQ(u.normalizeFilePath(""), "");
  EXPECT_EQ(u.normalizeFilePath("   "), "");
  EXPECT_EQ(u.normalizeFilePath("/"), "");
  EXPECT_EQ(u.normalizeFilePath("dir/"), "");
  EXPECT_EQ(u.normalizeFilePath("/abcdefghijklmnopqrstuvwxyz1234"), "/abcdefghijklmnopqrstuvwxyz1234");  // 31 chars
  EXPECT_EQ(u.normalizeFilePath("/abcdefghijklmnopqrstuvwxyz12345"), "");                                // 32 chars
  EXPECT_EQ(u.normalizeFilePath("abcdefghijklmnopqrstuvwxyz12345"), "");                                 // 32 with the slash
}

TEST(DBUtils, IsDBPath) {
  DBUtils u;
  EXPECT_TRUE(u.isDBPath("/__quarkdb__/people.jsonl"));
  EXPECT_TRUE(u.isDBPath("/__quarkdb__/x"));
  EXPECT_FALSE(u.isDBPath("/people.jsonl"));
  EXPECT_FALSE(u.isDBPath("/__quarkdb__"));
  EXPECT_FALSE(u.isDBPath("/other/__quarkdb__/x"));
}

// ------------------------------------------------------- json paths ------

namespace {

// Navigates `path` in `json` and returns the value serialised, "null" when
// the path is malformed or not found.
std::string at(const char* json, const char* path) {
  JsonDocument doc;
  EXPECT_FALSE(deserializeJson(doc, json)) << json;
  DBUtils u;
  JsonVariant found = u.navigateJsonPath(doc.as<JsonVariant>(), path);
  String out;
  serializeJson(found, out);
  return out.c_str();
}

const char* kDoc = R"({"a":{"b":{"c":5}},"arr":[10,{"k":"v"},[1,2]],"s":"str","n":7,"0":"zero","x y":1})";

}  // namespace

TEST(DBUtils, NavigateJsonPathObjectMembers) {
  EXPECT_EQ(at(kDoc, "n"), "7");
  EXPECT_EQ(at(kDoc, "s"), "\"str\"");
  EXPECT_EQ(at(kDoc, "a.b.c"), "5");
  EXPECT_EQ(at(kDoc, "a.b"), "{\"c\":5}");
  EXPECT_EQ(at(kDoc, "a"), "{\"b\":{\"c\":5}}");
  EXPECT_EQ(at(kDoc, "x y"), "1");   // keys may contain spaces
}

TEST(DBUtils, NavigateJsonPathArrayIndexWithBrackets) {
  EXPECT_EQ(at(kDoc, "arr[0]"), "10");
  EXPECT_EQ(at(kDoc, "arr[1].k"), "\"v\"");
  EXPECT_EQ(at(kDoc, "arr[2][1]"), "2");
  EXPECT_EQ(at(kDoc, "arr[1]"), "{\"k\":\"v\"}");
  EXPECT_EQ(at(R"({"a":[{"b":[0,0,0,0,0,{"c":{"f":9}}]}]})", "a[0].b[5].c.f"), "9");
  EXPECT_EQ(at(R"({"a":[{"b":[0,0,0,0,0,{"c":{"f":9}}]}]})", "a[00].b[05].c.f"), "9");   // leading zeros are fine
}

TEST(DBUtils, NavigateJsonPathArrayIndexWithDotSegment) {
  EXPECT_EQ(at(kDoc, "arr.0"), "10");
  EXPECT_EQ(at(kDoc, "arr.1.k"), "\"v\"");
  EXPECT_EQ(at(kDoc, "arr.2.1"), "2");
  EXPECT_EQ(at(kDoc, "arr.2[1]"), "2");
  EXPECT_EQ(at(kDoc, "arr[2].1"), "2");
}

TEST(DBUtils, NavigateJsonPathDotSegmentOnObjectIsAKey) {
  EXPECT_EQ(at(kDoc, "0"), "\"zero\"");          // "0" is a member name here, not an index
  EXPECT_EQ(at(kDoc, "[0]"), "null");            // brackets never look up members
  EXPECT_EQ(at(kDoc, "a[0]"), "null");
  EXPECT_EQ(at("[5,6]", "[1]"), "6");            // an array root can be indexed
  EXPECT_EQ(at("[5,6]", "1"), "6");
  EXPECT_EQ(at("[5,6]", "[1][0]"), "null");
}

TEST(DBUtils, NavigateJsonPathEmptyPathReturnsRoot) {
  EXPECT_EQ(at(R"({"n":7})", ""), "{\"n\":7}");
}

TEST(DBUtils, NavigateJsonPathMissingOrOutOfRange) {
  EXPECT_EQ(at(kDoc, "zzz"), "null");
  EXPECT_EQ(at(kDoc, "a.zzz"), "null");
  EXPECT_EQ(at(kDoc, "a.b.c.d"), "null");     // through a number
  EXPECT_EQ(at(kDoc, "s.x"), "null");         // through a string
  EXPECT_EQ(at(kDoc, "s[0]"), "null");
  EXPECT_EQ(at(kDoc, "arr[3]"), "null");
  EXPECT_EQ(at(kDoc, "arr.3"), "null");
  EXPECT_EQ(at(kDoc, "arr[2][2]"), "null");
  EXPECT_EQ(at(kDoc, "arr.x"), "null");       // non numeric segment on an array
  EXPECT_EQ(at(kDoc, "arr[0].k"), "null");    // member of a number
  EXPECT_EQ(at(R"({"a":null})", "a"), "null");
  EXPECT_EQ(at(R"({"a":null})", "a.b"), "null");
}

TEST(DBUtils, NavigateJsonPathMalformed) {
  EXPECT_EQ(at(kDoc, "."), "null");
  EXPECT_EQ(at(kDoc, ".n"), "null");
  EXPECT_EQ(at(kDoc, "n."), "null");
  EXPECT_EQ(at(kDoc, "a..b"), "null");
  EXPECT_EQ(at(kDoc, "a.b."), "null");
  EXPECT_EQ(at(kDoc, "arr.[0]"), "null");
  EXPECT_EQ(at(kDoc, "arr[0"), "null");
  EXPECT_EQ(at(kDoc, "arr0]"), "null");
  EXPECT_EQ(at(kDoc, "arr[]"), "null");
  EXPECT_EQ(at(kDoc, "arr[-1]"), "null");
  EXPECT_EQ(at(kDoc, "arr[1.0]"), "null");
  EXPECT_EQ(at(kDoc, "arr[ 0 ]"), "null");
  EXPECT_EQ(at(kDoc, "arr[x]"), "null");
  EXPECT_EQ(at(kDoc, "arr[0]k"), "null");     // something other than . or [ after ]
  EXPECT_EQ(at(kDoc, "arr[0]]"), "null");
  EXPECT_EQ(at(kDoc, "[[0]]"), "null");
  EXPECT_EQ(at(kDoc, "]"), "null");
  EXPECT_EQ(at(kDoc, "["), "null");
}

TEST(DBUtils, NavigateJsonPathIndexDigitLimit) {
  EXPECT_EQ(at("[1]", "[000000000]"), "1");        // 9 digits
  EXPECT_EQ(at("[1]", "[0000000000]"), "null");    // 10 digits
  EXPECT_EQ(at("[1]", "[99999999999999999999]"), "null");
  EXPECT_EQ(at("[1]", "99999999999999999999"), "null");
}

TEST(DBUtils, NavigateJsonPathNullPath) {
  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, R"({"n":7})"));
  DBUtils u;
  EXPECT_TRUE(u.navigateJsonPath(doc.as<JsonVariant>(), nullptr).isNull());
}

TEST(DBUtils, NavigateJsonPathDoesNotModifyTheDocument) {
  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, R"({"a":{"b":1},"arr":[1]})"));
  DBUtils u;
  u.navigateJsonPath(doc.as<JsonVariant>(), "a.zzz.yyy");
  u.navigateJsonPath(doc.as<JsonVariant>(), "arr[7]");
  u.navigateJsonPath(doc.as<JsonVariant>(), "new[0].x");
  String out;
  serializeJson(doc, out);
  EXPECT_EQ(std::string(out.c_str()), "{\"a\":{\"b\":1},\"arr\":[1]}");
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
