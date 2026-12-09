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

// Tests for DBAggregateProcessor and DBAggregateGroups in isolation
// (no filesystem involved).
#include <gtest/gtest.h>

#include <ArduinoJson.h>
#include <aggregate/aggregate_processor.h>

#include <climits>
#include <cmath>
#include <string>
#include <vector>

namespace {

// Feeds each json document to accumulate() and returns how many contributed.
int feed(DBAggregateProcessor& p, DBAggregateGroups& groups, const std::vector<const char*>& docs,
         const char* element, const char* groupBy, int type) {
  int contributed = 0;
  for (const char* json : docs) {
    JsonDocument doc;
    EXPECT_FALSE(deserializeJson(doc, json)) << json;
    if (p.accumulate(doc.as<JsonVariant>(), element, groupBy, type, &groups)) contributed++;
  }
  return contributed;
}

}  // namespace

// --------------------------------------------------------- type names ------

TEST(AggregateProcessor, TypeFromNameIsCaseInsensitiveAndTrimmed) {
  EXPECT_EQ(DBAggregateProcessor::typeFromName("MAX"), QUARKDB_AGGREGATE_MAX);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("MIN"), QUARKDB_AGGREGATE_MIN);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("SUM"), QUARKDB_AGGREGATE_SUM);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("AVG"), QUARKDB_AGGREGATE_AVG);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("COUNT"), QUARKDB_AGGREGATE_COUNT);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("max"), QUARKDB_AGGREGATE_MAX);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("Count"), QUARKDB_AGGREGATE_COUNT);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("  avg "), QUARKDB_AGGREGATE_AVG);
}

TEST(AggregateProcessor, TypeFromNameRejectsUnknownNames) {
  EXPECT_EQ(DBAggregateProcessor::typeFromName(""), -1);
  EXPECT_EQ(DBAggregateProcessor::typeFromName(" "), -1);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("MAXIMUM"), -1);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("MA"), -1);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("1"), -1);
  EXPECT_EQ(DBAggregateProcessor::typeFromName("MEDIAN"), -1);
}

TEST(AggregateProcessor, TypeNameRoundTrips) {
  for (int type = QUARKDB_AGGREGATE_MAX; type <= QUARKDB_AGGREGATE_COUNT; type++) {
    String name = DBAggregateProcessor::typeName(type);
    EXPECT_GT(name.length(), 0u);
    EXPECT_EQ(DBAggregateProcessor::typeFromName(name), type);
  }
  EXPECT_EQ(DBAggregateProcessor::typeName(0), "");
  EXPECT_EQ(DBAggregateProcessor::typeName(6), "");
  EXPECT_EQ(DBAggregateProcessor::typeName(-1), "");
}

TEST(AggregateProcessor, IsValidTypeBoundaries) {
  EXPECT_FALSE(DBAggregateProcessor::isValidType(0));
  EXPECT_TRUE(DBAggregateProcessor::isValidType(1));
  EXPECT_TRUE(DBAggregateProcessor::isValidType(5));
  EXPECT_FALSE(DBAggregateProcessor::isValidType(6));
  EXPECT_FALSE(DBAggregateProcessor::isValidType(-1));
  EXPECT_FALSE(DBAggregateProcessor::isValidType(INT_MAX));
  EXPECT_FALSE(DBAggregateProcessor::isValidType(INT_MIN));
}

TEST(AggregateProcessor, HasValue) {
  EXPECT_TRUE(DBAggregateProcessor::hasValue(QUARKDB_AGGREGATE_SUM, 0));
  EXPECT_TRUE(DBAggregateProcessor::hasValue(QUARKDB_AGGREGATE_COUNT, 0));
  EXPECT_FALSE(DBAggregateProcessor::hasValue(QUARKDB_AGGREGATE_MAX, 0));
  EXPECT_FALSE(DBAggregateProcessor::hasValue(QUARKDB_AGGREGATE_MIN, 0));
  EXPECT_FALSE(DBAggregateProcessor::hasValue(QUARKDB_AGGREGATE_AVG, 0));
  for (int type = QUARKDB_AGGREGATE_MAX; type <= QUARKDB_AGGREGATE_COUNT; type++) {
    EXPECT_TRUE(DBAggregateProcessor::hasValue(type, 1));
  }
}

// ------------------------------------------------------ conversions ------

TEST(AggregateProcessor, IsIntegral) {
  EXPECT_TRUE(DBAggregateProcessor::isIntegral(0));
  EXPECT_TRUE(DBAggregateProcessor::isIntegral(-0.0));
  EXPECT_TRUE(DBAggregateProcessor::isIntegral(43));
  EXPECT_TRUE(DBAggregateProcessor::isIntegral(-43));
  EXPECT_TRUE(DBAggregateProcessor::isIntegral(126.0));
  EXPECT_TRUE(DBAggregateProcessor::isIntegral(1e15));
  EXPECT_FALSE(DBAggregateProcessor::isIntegral(0.5));
  EXPECT_FALSE(DBAggregateProcessor::isIntegral(-0.5));
  EXPECT_FALSE(DBAggregateProcessor::isIntegral(35.8));
  EXPECT_FALSE(DBAggregateProcessor::isIntegral(9007199254740992.0));   // 2^53, beyond exact integers
  EXPECT_FALSE(DBAggregateProcessor::isIntegral(1e300));
  EXPECT_FALSE(DBAggregateProcessor::isIntegral(NAN));
  EXPECT_FALSE(DBAggregateProcessor::isIntegral(INFINITY));
  EXPECT_FALSE(DBAggregateProcessor::isIntegral(-INFINITY));
}

TEST(AggregateProcessor, RoundValueKeepsTwoDecimals) {
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(0), 0.0);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(46), 46.0);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(23.1), 23.1);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(4.43), 4.43);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(35.8), 35.8);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(5.0 / 3.0), 1.67);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(1.0 / 3.0), 0.33);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(-35.0 / 3.0), -11.67);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(2.004), 2.0);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(2.006), 2.01);
}

TEST(AggregateProcessor, RoundValueHalfAwayFromZero) {
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(0.125), 0.13);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(-0.125), -0.13);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(2.5), 2.5);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(0.005), 0.01);
}

TEST(AggregateProcessor, RoundValueRemovesSinglePrecisionNoise) {
  // Sums of float records as seen on the boards
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(126.00000190734863), 126.0);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(25.80000114440918), 25.8);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(23.399999618530273), 23.4);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(-0.0000001), 0.0);
}

TEST(AggregateProcessor, RoundValueLeavesSpecialAndHugeValuesAlone) {
  EXPECT_TRUE(std::isnan(DBAggregateProcessor::roundValue(NAN)));
  EXPECT_EQ(DBAggregateProcessor::roundValue(INFINITY), INFINITY);
  EXPECT_EQ(DBAggregateProcessor::roundValue(-INFINITY), -INFINITY);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(1e300), 1e300);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(6000000000.0), 6000000000.0);
  EXPECT_DOUBLE_EQ(DBAggregateProcessor::roundValue(6000000000.125), 6000000000.13);
}

TEST(AggregateProcessor, FormatNumberWholeNumbersHaveNoDecimals) {
  EXPECT_EQ(DBAggregateProcessor::formatNumber(0), "0");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(23), "23");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(-3), "-3");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(126.0), "126");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(23.004), "23");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(126.00000190734863), "126");   // float noise
  EXPECT_EQ(DBAggregateProcessor::formatNumber(6000000000.0), "6000000000");
}

TEST(AggregateProcessor, FormatNumberFractionsHaveTwoDecimals) {
  EXPECT_EQ(DBAggregateProcessor::formatNumber(23.1), "23.10");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(4.43), "4.43");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(35.8), "35.80");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(0.5), "0.50");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(0.05), "0.05");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(-2.25), "-2.25");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(-0.5), "-0.50");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(5.0 / 3.0), "1.67");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(-35.0 / 3.0), "-11.67");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(0.125), "0.13");
  EXPECT_EQ(DBAggregateProcessor::formatNumber(25.80000114440918), "25.80");   // float noise
  EXPECT_EQ(DBAggregateProcessor::formatNumber(1234567.891), "1234567.89");
}

// ----------------------------------------------------------- groups ------

TEST(AggregateGroups, StartsEmpty) {
  DBAggregateGroups groups;
  EXPECT_EQ(groups.size(), 0);
  EXPECT_TRUE(groups.first() == nullptr);
  EXPECT_TRUE(groups.find("") == nullptr);
  EXPECT_FALSE(groups.outOfMemory());
}

TEST(AggregateGroups, AddAndFindKeepInsertionOrder) {
  DBAggregateGroups groups;
  DBAggregateGroup* b = groups.add("b");
  DBAggregateGroup* a = groups.add("a");
  DBAggregateGroup* empty = groups.add("");
  ASSERT_TRUE(b != nullptr);
  ASSERT_TRUE(a != nullptr);
  ASSERT_TRUE(empty != nullptr);
  EXPECT_EQ(groups.size(), 3);
  EXPECT_EQ(groups.find("b"), b);
  EXPECT_EQ(groups.find("a"), a);
  EXPECT_EQ(groups.find(""), empty);
  EXPECT_TRUE(groups.find("c") == nullptr);
  EXPECT_TRUE(groups.find("B") == nullptr);   // keys are case sensitive
  EXPECT_EQ(groups.first(), b);
  EXPECT_EQ(groups.first()->next, a);
  EXPECT_EQ(groups.first()->next->next, empty);
  EXPECT_TRUE(empty->next == nullptr);
  EXPECT_EQ(b->count, 0);
  EXPECT_DOUBLE_EQ(b->sum, 0.0);
}

TEST(AggregateGroups, ClearRemovesEverything) {
  DBAggregateGroups groups;
  groups.add("a");
  groups.add("b");
  groups.clear();
  EXPECT_EQ(groups.size(), 0);
  EXPECT_TRUE(groups.first() == nullptr);
  EXPECT_TRUE(groups.find("a") == nullptr);
  EXPECT_TRUE(groups.add("c") != nullptr);
  EXPECT_EQ(groups.size(), 1);
}

// ------------------------------------------------------- accumulate ------

TEST(AggregateProcessor, AccumulateWithoutGroupUsesEmptyKey) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  EXPECT_EQ(feed(p, groups, {R"({"v":3})", R"({"v":1})", R"({"v":2})"}, "v", "", QUARKDB_AGGREGATE_SUM), 3);
  ASSERT_EQ(groups.size(), 1);
  DBAggregateGroup* g = groups.find("");
  ASSERT_TRUE(g != nullptr);
  EXPECT_EQ(g->count, 3);
  EXPECT_DOUBLE_EQ(g->sum, 6.0);
  EXPECT_DOUBLE_EQ(g->min, 1.0);
  EXPECT_DOUBLE_EQ(g->max, 3.0);
  EXPECT_DOUBLE_EQ(p.value(g, QUARKDB_AGGREGATE_MAX), 3.0);
  EXPECT_DOUBLE_EQ(p.value(g, QUARKDB_AGGREGATE_MIN), 1.0);
  EXPECT_DOUBLE_EQ(p.value(g, QUARKDB_AGGREGATE_SUM), 6.0);
  EXPECT_DOUBLE_EQ(p.value(g, QUARKDB_AGGREGATE_AVG), 2.0);
  EXPECT_DOUBLE_EQ(p.value(g, QUARKDB_AGGREGATE_COUNT), 3.0);
}

TEST(AggregateProcessor, AccumulateSkipsMissingNullAndNonNumeric) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  std::vector<const char*> docs = {R"({"v":5})", R"({})", R"({"v":null})", R"({"v":"5"})", R"({"v":true})",
                                   R"({"v":[5]})", R"({"v":{"x":5}})", R"({"v":7.5})"};
  EXPECT_EQ(feed(p, groups, docs, "v", "", QUARKDB_AGGREGATE_MAX), 2);
  DBAggregateGroup* g = groups.find("");
  ASSERT_TRUE(g != nullptr);
  EXPECT_EQ(g->count, 2);
  EXPECT_DOUBLE_EQ(g->max, 7.5);
  EXPECT_DOUBLE_EQ(g->min, 5.0);
}

TEST(AggregateProcessor, AccumulateCountAcceptsAnyNonNullValue) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  std::vector<const char*> docs = {R"({"v":5})", R"({})", R"({"v":null})", R"({"v":"5"})", R"({"v":false})",
                                   R"({"v":[]})", R"({"v":{}})"};
  EXPECT_EQ(feed(p, groups, docs, "v", "", QUARKDB_AGGREGATE_COUNT), 5);
  DBAggregateGroup* g = groups.find("");
  ASSERT_TRUE(g != nullptr);
  EXPECT_EQ(g->count, 5);
  EXPECT_DOUBLE_EQ(p.value(g, QUARKDB_AGGREGATE_COUNT), 5.0);
  // Non numeric values count as 0 in the running totals
  EXPECT_DOUBLE_EQ(g->sum, 5.0);
}

TEST(AggregateProcessor, AccumulateNonObjectDocumentIsSkipped) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  EXPECT_EQ(feed(p, groups, {"[1,2]", "5", "\"s\"", "null", "true"}, "v", "", QUARKDB_AGGREGATE_COUNT), 0);
  EXPECT_EQ(groups.size(), 0);
  // Except that an array document can be indexed
  EXPECT_EQ(feed(p, groups, {"[1,2]"}, "[1]", "", QUARKDB_AGGREGATE_SUM), 1);
  EXPECT_DOUBLE_EQ(groups.find("")->sum, 2.0);
}

TEST(AggregateProcessor, AccumulateGroupsByScalarKeys) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  std::vector<const char*> docs = {R"({"g":"x","v":1})", R"({"g":"y","v":2})", R"({"g":"x","v":4})",
                                   R"({"g":7,"v":8})",   R"({"g":7.5,"v":16})", R"({"g":true,"v":32})",
                                   R"({"g":false,"v":64})", R"({"g":"7","v":128})"};
  EXPECT_EQ(feed(p, groups, docs, "v", "g", QUARKDB_AGGREGATE_SUM), 8);
  EXPECT_EQ(groups.size(), 6);
  EXPECT_DOUBLE_EQ(groups.find("x")->sum, 5.0);
  EXPECT_DOUBLE_EQ(groups.find("y")->sum, 2.0);
  EXPECT_DOUBLE_EQ(groups.find("7")->sum, 136.0);     // the number 7 and the string "7" share a key
  EXPECT_DOUBLE_EQ(groups.find("7.5")->sum, 16.0);
  EXPECT_DOUBLE_EQ(groups.find("true")->sum, 32.0);
  EXPECT_DOUBLE_EQ(groups.find("false")->sum, 64.0);
  std::vector<std::string> order;
  for (DBAggregateGroup* g = groups.first(); g != nullptr; g = g->next) order.push_back(g->key.c_str());
  EXPECT_EQ(order, (std::vector<std::string>{"x", "y", "7", "7.5", "true", "false"}));
}

TEST(AggregateProcessor, AccumulateSkipsRecordsWithoutScalarGroupKey) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  std::vector<const char*> docs = {R"({"v":1})", R"({"g":null,"v":2})", R"({"g":[1],"v":4})", R"({"g":{"k":1},"v":8})",
                                   R"({"g":"ok","v":16})"};
  EXPECT_EQ(feed(p, groups, docs, "v", "g", QUARKDB_AGGREGATE_SUM), 1);
  EXPECT_EQ(groups.size(), 1);
  EXPECT_DOUBLE_EQ(groups.find("ok")->sum, 16.0);
}

TEST(AggregateProcessor, AccumulateChecksAggregateElementBeforeCreatingGroup) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  // A group must not appear just because the group key exists
  EXPECT_EQ(feed(p, groups, {R"({"g":"x"})", R"({"g":"y","v":"str"})"}, "v", "g", QUARKDB_AGGREGATE_SUM), 0);
  EXPECT_EQ(groups.size(), 0);
}

TEST(AggregateProcessor, AccumulateUsesJsonPathsForBothElements) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  std::vector<const char*> docs = {R"({"a":{"b":[{"c":1}]},"k":{"n":["p"]}})", R"({"a":{"b":[{"c":2}]},"k":{"n":["q"]}})",
                                   R"({"a":{"b":[{"c":4}]},"k":{"n":["p"]}})"};
  EXPECT_EQ(feed(p, groups, docs, "a.b[0].c", "k.n[0]", QUARKDB_AGGREGATE_SUM), 3);
  EXPECT_EQ(groups.size(), 2);
  EXPECT_DOUBLE_EQ(groups.find("p")->sum, 5.0);
  EXPECT_DOUBLE_EQ(groups.find("q")->sum, 2.0);
}

TEST(AggregateProcessor, AccumulateKeepsRunningMinMaxAcrossNegativeValues) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  EXPECT_EQ(feed(p, groups, {R"({"v":-1})", R"({"v":-10})", R"({"v":-5})"}, "v", "", QUARKDB_AGGREGATE_MAX), 3);
  DBAggregateGroup* g = groups.find("");
  EXPECT_DOUBLE_EQ(g->max, -1.0);
  EXPECT_DOUBLE_EQ(g->min, -10.0);
  EXPECT_DOUBLE_EQ(g->sum, -16.0);
}

TEST(AggregateProcessor, ValueOfMissingOrEmptyGroupIsZero) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  EXPECT_DOUBLE_EQ(p.value(nullptr, QUARKDB_AGGREGATE_MAX), 0.0);
  DBAggregateGroup* g = groups.add("a");
  for (int type = QUARKDB_AGGREGATE_MAX; type <= QUARKDB_AGGREGATE_COUNT; type++) {
    EXPECT_DOUBLE_EQ(p.value(g, type), 0.0);
  }
  EXPECT_DOUBLE_EQ(p.value(g, 0), 0.0);
}

TEST(AggregateProcessor, AccumulateReportsOutOfMemoryOnlyWhenAllocationFails) {
  DBAggregateProcessor p;
  DBAggregateGroups groups;
  EXPECT_EQ(feed(p, groups, {R"({"v":1})"}, "v", "", QUARKDB_AGGREGATE_SUM), 1);
  EXPECT_FALSE(groups.outOfMemory());
}
