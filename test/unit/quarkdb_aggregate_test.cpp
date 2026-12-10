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

// Tests for the aggregate API: getAggregate() and getAggregateByGroup(),
// backed by the in-memory SPIFFS mock.
//
// seedPeople() gives (see test_helpers.h):
//   name   age  temp  active  address.city  address.pin  tags      scores
//   alice   30  23.4  true    BLR           560001       [a,b]     [10,20,30]
//   bob     43  24.8  false   DEL           110001       [b]       [5]
//   carol   46  25.8  true    BLR           560002       []        [50,60]
//   dave    24  26.1  false   MUM           400001       [c]       [1,2]
//   erin    36  25.9  true    DEL           110002       [a]       [99]
#include "test_helpers.h"

// Aggregate values are reported rounded to two decimals, so they are compared
// to two decimals with a tolerance. That also absorbs the single precision
// noise float records pick up on the boards (a SUM of 126.0000019 is 126).
const double kTolerance = 0.01;
#define EXPECT_VALUE(actual, expected) EXPECT_NEAR((actual), (expected), kTolerance)

class AggregateTest : public QuarkDBTest {
 protected:
  // Keys of a getAggregateByGroup() result in the order they were stored.
  static std::vector<std::string> keys(JsonDocument& result) {
    std::vector<std::string> out;
    for (JsonPair kv : result.as<JsonObject>()) out.push_back(kv.key().c_str());
    return out;
  }

  int groupBy(const String& list, const String& selector, const String& element, const String& group, int type,
              JsonDocument& result) {
    return db.getAggregateByGroup(list, selector, element, group, type, &result);
  }

  static bool has(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
  }
};

// ------------------------------------------------------- constants ------

TEST_F(AggregateTest, TypeConstantsMatchTheDocumentedNumbers) {
  EXPECT_EQ(QUARKDB_AGGREGATE_MAX, 1);
  EXPECT_EQ(QUARKDB_AGGREGATE_MIN, 2);
  EXPECT_EQ(QUARKDB_AGGREGATE_SUM, 3);
  EXPECT_EQ(QUARKDB_AGGREGATE_AVG, 4);
  EXPECT_EQ(QUARKDB_AGGREGATE_COUNT, 5);
  // Short names usable as in quarkDB.getAggregate(..., MAX)
  EXPECT_EQ(MAX, 1);
  EXPECT_EQ(MIN, 2);
  EXPECT_EQ(SUM, 3);
  EXPECT_EQ(AVG, 4);
  EXPECT_EQ(COUNT, 5);
}

// ---------------------------------------------- each aggregate type ------

TEST_F(AggregateTest, AllTypesOverEveryRecord) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", MAX), 46);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", MIN), 24);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", SUM), 179);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", AVG), 35.8);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", COUNT), 5);
}

TEST_F(AggregateTest, NumericTypeConstantsWorkLikeTheEnum) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", 1), 46);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", 2), 24);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", 3), 179);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", 4), 35.8);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", 5), 5);
}

TEST_F(AggregateTest, SelectorRestrictsTheRecordsAggregated) {
  seedPeople();
  const char* over30 = R"({"age":{"$gt":30}})";   // bob 43, carol 46, erin 36
  EXPECT_VALUE(db.getAggregate("people", over30, "age", MAX), 46);
  EXPECT_VALUE(db.getAggregate("people", over30, "age", MIN), 36);
  EXPECT_VALUE(db.getAggregate("people", over30, "age", SUM), 125);
  EXPECT_VALUE(db.getAggregate("people", over30, "age", AVG), 41.67);   // 41.666.. rounded to two decimals
  EXPECT_VALUE(db.getAggregate("people", over30, "age", COUNT), 3);
  // Every selector operator works, as for getRecords()
  EXPECT_VALUE(db.getAggregate("people", R"({"address.city":"BLR"})", "age", SUM), 76);
  EXPECT_VALUE(db.getAggregate("people", R"({"active":false,"age":{"$lt":40}})", "age", SUM), 24);
  EXPECT_VALUE(db.getAggregate("people", R"({"scores":{"$eleMatch":{"$gte":50}}})", "age", COUNT), 2);
}

TEST_F(AggregateTest, FloatValuesKeepTwoDecimals) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "temp", MAX), 26.1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "temp", MIN), 23.4);
  EXPECT_VALUE(db.getAggregate("people", "{}", "temp", SUM), 126);   // 126.0000019 in single precision
  EXPECT_VALUE(db.getAggregate("people", "{}", "temp", AVG), 25.2);
  EXPECT_VALUE(db.getAggregate("people", "{}", "temp", COUNT), 5);
}

TEST_F(AggregateTest, ValuesAreRoundedToTwoDecimals) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":1}\n{\"v\":2}\n{\"v\":2}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", AVG), 1.67);   // 1.666..
  double value = 0;
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", AVG, &value), 3);
  EXPECT_DOUBLE_EQ(value, 1.67);   // rounded, not just close
  SPIFFS.writeRaw(listPath("raw"), "{\"g\":\"a\",\"v\":0.125}\n{\"g\":\"b\",\"v\":0.004}\n{\"g\":\"c\",\"v\":-0.125}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), 0.13);    // half away from zero
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), -0.13);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), 0);       // 0.004 -> 0.00
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", AVG), 0);
  JsonDocument result;
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", MAX, result), 3);
  EXPECT_VALUE(result["a"].as<double>(), 0.13);
  EXPECT_VALUE(result["b"].as<double>(), 0);
  EXPECT_TRUE(result["b"].is<int>());   // 0.00 stored as the integer 0
  EXPECT_VALUE(result["c"].as<double>(), -0.13);
}

TEST_F(AggregateTest, SinglePrecisionNoiseIsRoundedAway) {
  // Float records (what ArduinoJson keeps for 23.4 etc.) sum with noise such
  // as 126.0000019; the reported values are clean two decimal numbers
  SPIFFS.writeRaw(listPath("raw"), "{\"g\":\"a\",\"v\":23.4}\n{\"g\":\"a\",\"v\":24.8}\n{\"g\":\"a\",\"v\":25.8}\n{\"g\":\"b\",\"v\":26.1}\n{\"g\":\"b\",\"v\":25.9}\n");
  double value = 0;
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", SUM, &value), 5);
  EXPECT_DOUBLE_EQ(value, 126.0);
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", AVG, &value), 5);
  EXPECT_DOUBLE_EQ(value, 25.2);
  EXPECT_EQ(db.getAggregate("raw", "{\"g\":\"a\"}", "v", AVG, &value), 3);
  EXPECT_DOUBLE_EQ(value, 24.67);   // 74.0/3 = 24.666..
  JsonDocument result;
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", SUM, result), 2);
  EXPECT_VALUE(result["a"].as<double>(), 74.0);
  EXPECT_TRUE(result["a"].is<int>());   // 74.0000009 rounds to the whole number 74
  EXPECT_VALUE(result["b"].as<double>(), 52.0);
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", MAX, result), 2);
  EXPECT_VALUE(result["a"].as<double>(), 25.8);
  EXPECT_VALUE(result["b"].as<double>(), 26.1);
}

TEST_F(AggregateTest, DoubleOverloadReturnsContributingCountAndSameValue) {
  seedPeople();
  double value = -1;
  EXPECT_EQ(db.getAggregate("people", "{}", "temp", MAX, &value), 5);
  EXPECT_VALUE(value, 26.1);
  EXPECT_EQ(db.getAggregate("people", "{}", "temp", MIN, &value), 5);
  EXPECT_VALUE(value, 23.4);
  EXPECT_EQ(db.getAggregate("people", "{}", "temp", SUM, &value), 5);
  EXPECT_VALUE(value, 126.0);
  EXPECT_EQ(db.getAggregate("people", "{}", "temp", AVG, &value), 5);
  EXPECT_VALUE(value, 25.2);
  EXPECT_EQ(db.getAggregate("people", "{}", "age", AVG, &value), 5);
  EXPECT_VALUE(value, 35.8);
  EXPECT_EQ(db.getAggregate("people", "{}", "age", COUNT, &value), 5);
  EXPECT_VALUE(value, 5.0);
  // Both forms report the same (rounded) value
  EXPECT_EQ(db.getAggregate("people", "{}", "temp", AVG, &value), 5);
  EXPECT_DOUBLE_EQ(db.getAggregate("people", "{}", "temp", AVG), value);
}

TEST_F(AggregateTest, DoubleOverloadAcceptsNullResultPointer) {
  seedPeople();
  EXPECT_EQ(db.getAggregate("people", "{}", "age", MAX, nullptr), 5);
}

// ------------------------------------------------------- json paths ------

TEST_F(AggregateTest, NestedObjectPath) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "address.pin", MAX), 560002);
  EXPECT_VALUE(db.getAggregate("people", "{}", "address.pin", MIN), 110001);
  EXPECT_VALUE(db.getAggregate("people", "{}", "address.pin", SUM), 1740007);
  EXPECT_VALUE(db.getAggregate("people", "{}", "address.pin", COUNT), 5);
}

TEST_F(AggregateTest, ArrayIndexPathWithBrackets) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[0]", MAX), 99);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[0]", MIN), 1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[0]", SUM), 165);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[0]", AVG), 33);   // 165 / 5
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[0]", COUNT), 5);
}

TEST_F(AggregateTest, ArrayIndexPathWithDotIndexIsEquivalent) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores.1", SUM), 82);   // alice 20, carol 60, dave 2
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[1]", SUM), 82);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores.1", COUNT), 3);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[1]", COUNT), 3);
}

TEST_F(AggregateTest, RecordsWithoutTheIndexAreSkipped) {
  seedPeople();
  // Only alice has a third score
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[2]", COUNT), 1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[2]", MAX), 30);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[2]", MIN), 30);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[2]", AVG), 30);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[2]", SUM), 30);
  // Nobody has a fourth
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[3]", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[3]", MAX), -1);
}

TEST_F(AggregateTest, DeepMixedPath) {
  SPIFFS.writeRaw(listPath("deep"),
                  "{\"a\":[{\"b\":[0,{\"c\":{\"f\":5}}]},{\"b\":[0,{\"c\":{\"f\":7}}]}]}\n"
                  "{\"a\":[{\"b\":[0,{\"c\":{\"f\":1}}]}]}\n"
                  "{\"a\":[]}\n");
  EXPECT_VALUE(db.getAggregate("deep", "{}", "a[0].b[1].c.f", SUM), 6);
  EXPECT_VALUE(db.getAggregate("deep", "{}", "a[1].b[1].c.f", SUM), 7);
  EXPECT_VALUE(db.getAggregate("deep", "{}", "a.0.b.1.c.f", SUM), 6);
  EXPECT_VALUE(db.getAggregate("deep", "{}", "a[0].b[1].c.f", COUNT), 2);
  EXPECT_VALUE(db.getAggregate("deep", "{}", "a[5].b[1].c.f", COUNT), 0);
}

TEST_F(AggregateTest, MalformedPathMatchesNothing) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[x]", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[-1]", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "address..pin", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", ".age", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age.", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "scores[", MAX), -1);
}

TEST_F(AggregateTest, PathThroughScalarMatchesNothing) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "age.x", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "name[0]", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "address[0]", COUNT), 0);   // brackets index arrays only
}

TEST_F(AggregateTest, ElementNameIsTrimmed) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "  age ", MAX), 46);
  JsonDocument result;
  EXPECT_EQ(groupBy("people", "{}", " age", " address.city ", MAX, result), 3);
}

// --------------------------------------------- data type handling ------

TEST_F(AggregateTest, MissingElementsAreSkipped) {
  SPIFFS.writeRaw(listPath("raw"),
                  "{\"v\":10}\n"
                  "{\"other\":1}\n"
                  "{\"v\":30}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", COUNT), 2);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), 40);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", AVG), 20);   // 40 / 2, not 40 / 3
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), 10);
}

TEST_F(AggregateTest, NullElementsCountAsMissing) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":null}\n{\"v\":4}\n{\"v\":null}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", COUNT), 1);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), 4);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), 4);
}

TEST_F(AggregateTest, NonNumbersAreSkippedByMaxMinSumAvg) {
  SPIFFS.writeRaw(listPath("raw"),
                  "{\"v\":\"12\"}\n"      // a numeric-looking string is still a string
                  "{\"v\":true}\n"
                  "{\"v\":[1,2]}\n"
                  "{\"v\":{\"n\":1}}\n"
                  "{\"v\":7}\n"
                  "{\"v\":\"x\"}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), 7);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), 7);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), 7);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", AVG), 7);
  double value = 0;
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", SUM, &value), 1);
  EXPECT_DOUBLE_EQ(value, 7.0);
}

TEST_F(AggregateTest, CountAcceptsAnyNonNullValue) {
  SPIFFS.writeRaw(listPath("raw"),
                  "{\"v\":\"12\"}\n"
                  "{\"v\":true}\n"
                  "{\"v\":false}\n"
                  "{\"v\":[]}\n"
                  "{\"v\":{}}\n"
                  "{\"v\":7}\n"
                  "{\"v\":\"\"}\n"
                  "{\"v\":null}\n"
                  "{}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", COUNT), 7);
  double value = 0;
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", COUNT, &value), 7);
  EXPECT_DOUBLE_EQ(value, 7.0);
}

TEST_F(AggregateTest, CountOfStringsBooleansAndArrays) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "name", COUNT), 5);
  EXPECT_VALUE(db.getAggregate("people", "{}", "active", COUNT), 5);
  EXPECT_VALUE(db.getAggregate("people", "{}", "tags", COUNT), 5);      // empty array is a value
  EXPECT_VALUE(db.getAggregate("people", "{}", "tags[0]", COUNT), 4);   // carol has none
  EXPECT_VALUE(db.getAggregate("people", "{}", "address", COUNT), 5);
}

TEST_F(AggregateTest, OnlyNonNumericValuesGivesNoValueForMaxMinAvgAndZeroForSumCount) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "name", MAX), -1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "name", MIN), -1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "name", AVG), -1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "name", SUM), 0);
  EXPECT_VALUE(db.getAggregate("people", "{}", "active", MAX), -1);   // booleans are not numbers
  EXPECT_VALUE(db.getAggregate("people", "{}", "active", SUM), 0);
  double value = 99;
  EXPECT_EQ(db.getAggregate("people", "{}", "name", MAX, &value), 0);
  EXPECT_DOUBLE_EQ(value, 0.0);
}

TEST_F(AggregateTest, IntegerAndFloatValuesMix) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":1}\n{\"v\":2.5}\n{\"v\":-0.5}\n");
  double value = 0;
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", SUM, &value), 3);
  EXPECT_VALUE(value, 3.0);
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", AVG, &value), 3);
  EXPECT_VALUE(value, 1.0);
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", MAX, &value), 3);
  EXPECT_VALUE(value, 2.5);
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", MIN, &value), 3);
  EXPECT_VALUE(value, -0.5);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), 2.5);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), -0.5);
}

TEST_F(AggregateTest, NegativeValues) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":-10}\n{\"v\":-20}\n{\"v\":-5}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), -5);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), -20);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), -35);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", AVG), -11.67);   // -11.666.. rounded
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", COUNT), 3);
}

TEST_F(AggregateTest, ValueOfMinusOneIsAmbiguousInValueApiButNotInCountApi) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":-1}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), -1);
  double value = 0;
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", MAX, &value), 1);   // one record contributed
  EXPECT_VALUE(value, -1.0);
}

TEST_F(AggregateTest, ZeroValuesAreRealValues) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":0}\n{\"v\":0}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), 0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), 0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", AVG), 0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), 0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", COUNT), 2);
}

TEST_F(AggregateTest, SingleRecordHasSameValueForEveryType) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":42}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), 42);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), 42);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), 42);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", AVG), 42);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", COUNT), 1);
}

TEST_F(AggregateTest, LargeValuesAreNotClamped) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":2000000000}\n{\"v\":2000000000}\n{\"v\":-5000000000}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), 2000000000.0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), -5000000000.0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), -1000000000.0);
  EXPECT_VALUE(db.getAggregate("raw", "{\"v\":{\"$gt\":0}}", "v", SUM), 4000000000.0);
  double value = 0;
  EXPECT_EQ(db.getAggregate("raw", "{\"v\":{\"$gt\":0}}", "v", SUM, &value), 2);
  EXPECT_VALUE(value, 4000000000.0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", AVG), -333333333.33);
}

TEST_F(AggregateTest, ExactIntBoundariesAreOrdinaryValues) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":2147483647}\n{\"v\":-2147483648}\n");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MAX), 2147483647.0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", MIN), -2147483648.0);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), -1);   // the real sum, not an error
  double value = 0;
  EXPECT_EQ(db.getAggregate("raw", "{}", "v", SUM, &value), 2);
  EXPECT_VALUE(value, -1.0);
}

// ------------------------------------------------ list conditions ------

TEST_F(AggregateTest, EmptyList) {
  ASSERT_TRUE(db.createList("empty"));
  EXPECT_VALUE(db.getAggregate("empty", "{}", "v", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("empty", "{}", "v", SUM), 0);
  EXPECT_VALUE(db.getAggregate("empty", "{}", "v", MAX), -1);
  EXPECT_VALUE(db.getAggregate("empty", "{}", "v", MIN), -1);
  EXPECT_VALUE(db.getAggregate("empty", "{}", "v", AVG), -1);
  double value = 5;
  EXPECT_EQ(db.getAggregate("empty", "{}", "v", AVG, &value), 0);
  EXPECT_VALUE(value, 0.0);
}

TEST_F(AggregateTest, NoRecordMatchesSelector) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", R"({"age":{"$gt":100}})", "age", COUNT), 0);
  EXPECT_VALUE(db.getAggregate("people", R"({"age":{"$gt":100}})", "age", SUM), 0);
  EXPECT_VALUE(db.getAggregate("people", R"({"age":{"$gt":100}})", "age", MAX), -1);
  EXPECT_VALUE(db.getAggregate("people", R"({"age":{"$gt":100}})", "age", MIN), -1);
  EXPECT_VALUE(db.getAggregate("people", R"({"age":{"$gt":100}})", "age", AVG), -1);
}

TEST_F(AggregateTest, SkipsCorruptAndBlankLines) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":1}\n\n{broken\n\r\n{\"v\":2}\n[1,2]\n5\n\"s\"\n{\"v\":3}");
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", COUNT), 3);
  EXPECT_VALUE(db.getAggregate("raw", "{}", "v", SUM), 6);
}

TEST_F(AggregateTest, AggregatesEveryRecordRegardlessOfMaxRecords) {
  ASSERT_TRUE(db.createList("big"));
  for (int i = 1; i <= 300; i++) ASSERT_TRUE(add("big", (std::string("{\"v\":") + std::to_string(i) + "}").c_str()));
  db.setMaxRecords(2);
  EXPECT_VALUE(db.getAggregate("big", "{}", "v", COUNT), 300);
  EXPECT_VALUE(db.getAggregate("big", "{}", "v", SUM), 45150);
  EXPECT_VALUE(db.getAggregate("big", "{}", "v", MAX), 300);
  EXPECT_VALUE(db.getAggregate("big", "{}", "v", MIN), 1);
  EXPECT_VALUE(db.getAggregate("big", "{}", "v", AVG), 150.5);
}

TEST_F(AggregateTest, ListNameIsTrimmed) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("  people ", "{}", "age", MAX), 46);
}

// ------------------------------------------------------- error paths ------

TEST_F(AggregateTest, InvalidAggregateTypeReturnsError) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", 0), -1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", 6), -1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", -1), -1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", 100), -1);
  EXPECT_TRUE(has(Serial.output(), "Invalid aggregate type"));
  double value = 7;
  EXPECT_EQ(db.getAggregate("people", "{}", "age", 0, &value), -1);
  EXPECT_DOUBLE_EQ(value, 0.0);
}

TEST_F(AggregateTest, EmptyElementReturnsError) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{}", "", MAX), -1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "   ", COUNT), -1);
  EXPECT_TRUE(has(Serial.output(), "Empty aggregate element"));
}

TEST_F(AggregateTest, InvalidSelectorReturnsError) {
  seedPeople();
  EXPECT_VALUE(db.getAggregate("people", "{not json", "age", MAX), -1);
  EXPECT_VALUE(db.getAggregate("people", "", "age", COUNT), -1);
  double value = 7;
  EXPECT_EQ(db.getAggregate("people", "{not json", "age", COUNT, &value), -1);
  EXPECT_DOUBLE_EQ(value, 0.0);
}

TEST_F(AggregateTest, MissingOrInvalidListReturnsError) {
  EXPECT_VALUE(db.getAggregate("ghost", "{}", "age", COUNT), -1);
  EXPECT_VALUE(db.getAggregate("bad name", "{}", "age", COUNT), -1);
  EXPECT_VALUE(db.getAggregate("", "{}", "age", COUNT), -1);
  EXPECT_VALUE(db.getAggregate("abcdefghijklm", "{}", "age", COUNT), -1);
  double value = 7;
  EXPECT_EQ(db.getAggregate("ghost", "{}", "age", SUM, &value), -1);
  EXPECT_DOUBLE_EQ(value, 0.0);
}

TEST_F(AggregateTest, FileOpenFailureReturnsError) {
  seedPeople();
  SPIFFS.failOpen("r");
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", COUNT), -1);
  JsonDocument result;
  EXPECT_EQ(groupBy("people", "{}", "age", "address.city", COUNT, result), -1);
}

TEST_F(AggregateTest, DeletedListReturnsError) {
  seedPeople();
  ASSERT_TRUE(db.deleteList("people"));
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", COUNT), -1);
}

TEST_F(AggregateTest, AggregateAfterUpdateAndDeleteSeesCurrentData) {
  seedPeople();
  EXPECT_EQ(update("people", R"({"name":"alice"})", R"({"name":"alice","age":50})"), 1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", MAX), 50);
  EXPECT_EQ(db.deleteRecords("people", R"({"name":"alice"})"), 1);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", MAX), 46);
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", COUNT), 4);
}

TEST_F(AggregateTest, RecoversInterruptedRewriteBeforeAggregating) {
  seedPeople();
  // A complete ".new" file from an interrupted rewrite replaces the list
  SPIFFS.writeRaw(newPath("people"), "{\"age\":7}\n");
  EXPECT_VALUE(db.getAggregate("people", "{}", "age", MAX), 7);
  EXPECT_FALSE(SPIFFS.exists(newPath("people").c_str()));
}

// ------------------------------------------------------------ group by ------

TEST_F(AggregateTest, GroupByStringElementAllTypes) {
  seedPeople();
  JsonDocument result;
  ASSERT_EQ(groupBy("people", "{}", "age", "address.city", MAX, result), 3);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"BLR", "DEL", "MUM"}));   // first-seen order
  EXPECT_EQ(result["BLR"].as<int>(), 46);
  EXPECT_EQ(result["DEL"].as<int>(), 43);
  EXPECT_EQ(result["MUM"].as<int>(), 24);

  ASSERT_EQ(groupBy("people", "{}", "age", "address.city", MIN, result), 3);
  EXPECT_EQ(result["BLR"].as<int>(), 30);
  EXPECT_EQ(result["DEL"].as<int>(), 36);
  EXPECT_EQ(result["MUM"].as<int>(), 24);

  ASSERT_EQ(groupBy("people", "{}", "age", "address.city", SUM, result), 3);
  EXPECT_EQ(result["BLR"].as<int>(), 76);
  EXPECT_EQ(result["DEL"].as<int>(), 79);
  EXPECT_EQ(result["MUM"].as<int>(), 24);

  ASSERT_EQ(groupBy("people", "{}", "age", "address.city", AVG, result), 3);
  EXPECT_VALUE(result["BLR"].as<double>(), 38.0);
  EXPECT_VALUE(result["DEL"].as<double>(), 39.5);
  EXPECT_VALUE(result["MUM"].as<double>(), 24.0);

  ASSERT_EQ(groupBy("people", "{}", "age", "address.city", COUNT, result), 3);
  EXPECT_EQ(result["BLR"].as<int>(), 2);
  EXPECT_EQ(result["DEL"].as<int>(), 2);
  EXPECT_EQ(result["MUM"].as<int>(), 1);
}

TEST_F(AggregateTest, GroupByResultIsAnObjectWithIntegerOrFloatValues) {
  seedPeople();
  JsonDocument result;
  ASSERT_EQ(groupBy("people", "{}", "age", "address.city", AVG, result), 3);
  ASSERT_TRUE(result.is<JsonObject>());
  EXPECT_EQ(result.size(), 3u);
  EXPECT_TRUE(result["BLR"].is<int>());      // 38 has no fraction, stored as integer
  EXPECT_FALSE(result["DEL"].is<int>());     // 39.5 stored as a floating point number
  EXPECT_TRUE(result["DEL"].is<float>());
  String json;
  serializeJson(result, json);
  EXPECT_EQ(std::string(json.c_str()), "{\"BLR\":38,\"DEL\":39.5,\"MUM\":24}");
}

TEST_F(AggregateTest, GroupBySelectorApplies) {
  seedPeople();
  JsonDocument result;
  ASSERT_EQ(groupBy("people", R"({"active":true})", "age", "address.city", SUM, result), 2);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"BLR", "DEL"}));
  EXPECT_EQ(result["BLR"].as<int>(), 76);   // alice + carol
  EXPECT_EQ(result["DEL"].as<int>(), 36);   // erin
  EXPECT_TRUE(result["MUM"].isNull());
}

TEST_F(AggregateTest, GroupByBooleanElement) {
  seedPeople();
  JsonDocument result;
  ASSERT_EQ(groupBy("people", "{}", "age", "active", SUM, result), 2);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"true", "false"}));
  EXPECT_EQ(result["true"].as<int>(), 112);   // 30 + 46 + 36
  EXPECT_EQ(result["false"].as<int>(), 67);   // 43 + 24
}

TEST_F(AggregateTest, GroupByNumericElementUsesTheNumberAsKey) {
  seedPeople();
  JsonDocument result;
  ASSERT_EQ(groupBy("people", "{}", "age", "age", COUNT, result), 5);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"30", "43", "46", "24", "36"}));
  EXPECT_EQ(result["30"].as<int>(), 1);

  ASSERT_EQ(groupBy("people", "{}", "temp", "scores[0]", MAX, result), 5);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"10", "5", "50", "1", "99"}));
  EXPECT_VALUE(result["99"].as<double>(), 25.9);

  SPIFFS.writeRaw(listPath("raw"), "{\"k\":2.5,\"v\":1}\n{\"k\":2.5,\"v\":2}\n{\"k\":-1,\"v\":3}\n");
  ASSERT_EQ(groupBy("raw", "{}", "v", "k", SUM, result), 2);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"2.5", "-1"}));
  EXPECT_EQ(result["2.5"].as<int>(), 3);
  EXPECT_EQ(result["-1"].as<int>(), 3);
}

TEST_F(AggregateTest, GroupByArrayIndexElement) {
  seedPeople();
  JsonDocument result;
  // carol has no tags[0] and is skipped
  ASSERT_EQ(groupBy("people", "{}", "age", "tags[0]", SUM, result), 3);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"a", "b", "c"}));
  EXPECT_EQ(result["a"].as<int>(), 66);   // alice 30 + erin 36
  EXPECT_EQ(result["b"].as<int>(), 43);
  EXPECT_EQ(result["c"].as<int>(), 24);
  ASSERT_EQ(groupBy("people", "{}", "age", "tags.0", SUM, result), 3);
  EXPECT_EQ(result["a"].as<int>(), 66);
}

TEST_F(AggregateTest, GroupByMissingElementSkipsTheRecord) {
  SPIFFS.writeRaw(listPath("raw"),
                  "{\"g\":\"x\",\"v\":1}\n"
                  "{\"v\":2}\n"
                  "{\"g\":null,\"v\":4}\n"
                  "{\"g\":\"x\",\"v\":8}\n");
  JsonDocument result;
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", SUM, result), 1);
  EXPECT_EQ(result["x"].as<int>(), 9);
  EXPECT_EQ(result.size(), 1u);
}

TEST_F(AggregateTest, GroupByObjectOrArrayElementSkipsTheRecord) {
  seedPeople();
  JsonDocument result;
  EXPECT_EQ(groupBy("people", "{}", "age", "address", SUM, result), 0);
  EXPECT_TRUE(result.is<JsonObject>());
  EXPECT_EQ(result.size(), 0u);
  EXPECT_EQ(groupBy("people", "{}", "age", "scores", COUNT, result), 0);
  EXPECT_EQ(result.size(), 0u);
  EXPECT_EQ(groupBy("people", "{}", "age", "nope", COUNT, result), 0);
}

TEST_F(AggregateTest, GroupByAggregateElementMissingSkipsTheRecord) {
  SPIFFS.writeRaw(listPath("raw"),
                  "{\"g\":\"x\",\"v\":1}\n"
                  "{\"g\":\"y\"}\n"              // y has no value: no group
                  "{\"g\":\"z\",\"v\":\"s\"}\n"  // z only has a string: no group for SUM
                  "{\"g\":\"x\",\"v\":null}\n");
  JsonDocument result;
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", SUM, result), 1);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"x"}));
  EXPECT_EQ(result["x"].as<int>(), 1);
  // COUNT does count the string
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", COUNT, result), 2);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"x", "z"}));
  EXPECT_EQ(result["x"].as<int>(), 1);
  EXPECT_EQ(result["z"].as<int>(), 1);
}

TEST_F(AggregateTest, GroupByEmptyStringKey) {
  SPIFFS.writeRaw(listPath("raw"), "{\"g\":\"\",\"v\":1}\n{\"g\":\"\",\"v\":2}\n{\"g\":\"a\",\"v\":4}\n");
  JsonDocument result;
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", SUM, result), 2);
  EXPECT_EQ(keys(result), (std::vector<std::string>{"", "a"}));
  EXPECT_EQ(result[""].as<int>(), 3);
  EXPECT_EQ(result["a"].as<int>(), 4);
}

TEST_F(AggregateTest, GroupBySameElementAsAggregate) {
  SPIFFS.writeRaw(listPath("raw"), "{\"v\":1}\n{\"v\":1}\n{\"v\":2}\n");
  JsonDocument result;
  ASSERT_EQ(groupBy("raw", "{}", "v", "v", COUNT, result), 2);
  EXPECT_EQ(result["1"].as<int>(), 2);
  EXPECT_EQ(result["2"].as<int>(), 1);
  ASSERT_EQ(groupBy("raw", "{}", "v", "v", SUM, result), 2);
  EXPECT_EQ(result["1"].as<int>(), 2);
  EXPECT_EQ(result["2"].as<int>(), 2);
}

TEST_F(AggregateTest, GroupByNegativeAndFloatValues) {
  SPIFFS.writeRaw(listPath("raw"), "{\"g\":\"a\",\"v\":-1.5}\n{\"g\":\"a\",\"v\":-2.5}\n{\"g\":\"b\",\"v\":0.25}\n");
  JsonDocument result;
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", MIN, result), 2);
  EXPECT_VALUE(result["a"].as<double>(), -2.5);
  EXPECT_VALUE(result["b"].as<double>(), 0.25);
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", SUM, result), 2);
  EXPECT_TRUE(result["a"].is<int>());   // -4.0 stored as -4
  EXPECT_EQ(result["a"].as<int>(), -4);
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", AVG, result), 2);
  EXPECT_VALUE(result["a"].as<double>(), -2.0);
}

TEST_F(AggregateTest, GroupByLargeValuesAreNotClamped) {
  SPIFFS.writeRaw(listPath("raw"), "{\"g\":\"a\",\"v\":3000000000}\n{\"g\":\"a\",\"v\":3000000000}\n");
  JsonDocument result;
  ASSERT_EQ(groupBy("raw", "{}", "v", "g", SUM, result), 1);
  EXPECT_VALUE(result["a"].as<double>(), 6000000000.0);
  EXPECT_EQ(result["a"].as<long long>(), 6000000000LL);
}

TEST_F(AggregateTest, GroupByReplacesPreviousResultContent) {
  seedPeople();
  JsonDocument result;
  result["stale"] = 1;
  ASSERT_EQ(groupBy("people", "{}", "age", "address.city", COUNT, result), 3);
  EXPECT_TRUE(result["stale"].isNull());
  EXPECT_EQ(result.size(), 3u);
  // Cleared even when the call fails
  EXPECT_EQ(groupBy("ghost", "{}", "age", "address.city", COUNT, result), -1);
  EXPECT_TRUE(result.is<JsonObject>());
  EXPECT_EQ(result.size(), 0u);
}

TEST_F(AggregateTest, GroupByOnEmptyListOrNoMatch) {
  ASSERT_TRUE(db.createList("empty"));
  JsonDocument result;
  EXPECT_EQ(groupBy("empty", "{}", "v", "g", SUM, result), 0);
  EXPECT_TRUE(result.is<JsonObject>());
  EXPECT_EQ(result.size(), 0u);
  seedPeople();
  EXPECT_EQ(groupBy("people", R"({"age":{"$gt":100}})", "age", "address.city", MAX, result), 0);
  EXPECT_EQ(result.size(), 0u);
}

TEST_F(AggregateTest, GroupByManyGroups) {
  ASSERT_TRUE(db.createList("big"));
  for (int i = 0; i < 300; i++) {
    std::string json = "{\"g\":\"g" + std::to_string(i % 100) + "\",\"v\":" + std::to_string(i) + "}";
    ASSERT_TRUE(add("big", json.c_str()));
  }
  JsonDocument result;
  ASSERT_EQ(groupBy("big", "{}", "v", "g", COUNT, result), 100);
  EXPECT_EQ(result.size(), 100u);
  EXPECT_EQ(result["g0"].as<int>(), 3);
  EXPECT_EQ(result["g99"].as<int>(), 3);
  ASSERT_EQ(groupBy("big", "{}", "v", "g", SUM, result), 100);
  EXPECT_EQ(result["g0"].as<int>(), 0 + 100 + 200);
  EXPECT_EQ(result["g99"].as<int>(), 99 + 199 + 299);
  ASSERT_EQ(groupBy("big", "{}", "v", "g", MAX, result), 100);
  EXPECT_EQ(result["g7"].as<int>(), 207);
}

TEST_F(AggregateTest, GroupByErrors) {
  seedPeople();
  JsonDocument result;
  EXPECT_EQ(groupBy("people", "{}", "age", "address.city", 0, result), -1);
  EXPECT_EQ(groupBy("people", "{}", "age", "address.city", 6, result), -1);
  EXPECT_EQ(groupBy("people", "{}", "", "address.city", MAX, result), -1);
  EXPECT_EQ(groupBy("people", "{}", "age", "", MAX, result), -1);
  EXPECT_EQ(groupBy("people", "{}", "age", "  ", MAX, result), -1);
  EXPECT_TRUE(has(Serial.output(), "Empty group by element"));
  EXPECT_EQ(groupBy("people", "{bad", "age", "address.city", MAX, result), -1);
  EXPECT_EQ(groupBy("ghost", "{}", "age", "address.city", MAX, result), -1);
  EXPECT_EQ(groupBy("bad name", "{}", "age", "address.city", MAX, result), -1);
  EXPECT_EQ(db.getAggregateByGroup("people", "{}", "age", "address.city", MAX, nullptr), -1);
}

TEST_F(AggregateTest, AggregateWorksOnCompactLists) {
  ASSERT_TRUE(db.createList("cpeople", true));
  ASSERT_TRUE(add("cpeople", R"({"name":"alice","age":30,"city":"BLR"})"));
  ASSERT_TRUE(add("cpeople", R"({"name":"bob","age":46,"city":"BLR"})"));
  ASSERT_TRUE(add("cpeople", R"({"name":"carol","age":24,"city":"DEL"})"));
  EXPECT_VALUE(db.getAggregate("cpeople", "{}", "age", MAX), 46);
  EXPECT_VALUE(db.getAggregate("cpeople", "{\"city\":\"BLR\"}", "age", AVG), 38);
  JsonDocument result;
  ASSERT_EQ(groupBy("cpeople", "{}", "age", "city", SUM, result), 2);
  EXPECT_EQ(result["BLR"].as<int>(), 76);
  EXPECT_EQ(result["DEL"].as<int>(), 24);
  Serial.reset();
  Serial.feed("QUARKDB>db.cpeople.find({}).aggregate(\"AVG\" , \"age\")\n");
  db.processSerialCommand();
  EXPECT_TRUE(has(Serial.output(), "33.33"));
}
