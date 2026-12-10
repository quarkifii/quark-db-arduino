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

// Tests for CommandUtils, the text helpers shared by the read and write
// command line parsers (no filesystem involved).
#include <gtest/gtest.h>

#include <command/command_utils.h>

#include <string>

TEST(CommandUtils, SterilizeCommandPart) {
  EXPECT_EQ(CommandUtils::sterilizeCommandPart("db.x.find({})"), "");
  EXPECT_EQ(CommandUtils::sterilizeCommandPart("db.x.find({}).aggregate(\"MAX\" , \"a\")"), "");
  EXPECT_EQ(CommandUtils::sterilizeCommandPart("db.x.find({}"), "ERROR:Use valid command");
  EXPECT_EQ(CommandUtils::sterilizeCommandPart("db.x.find({})x"), "ERROR:Use valid command");
  EXPECT_EQ(CommandUtils::sterilizeCommandPart("db.x.find"), "ERROR:Use valid command");
}

TEST(CommandUtils, SterilizeCommandList) {
  EXPECT_EQ(CommandUtils::sterilizeCommandList("db.x.add( {\"a\":1} )", "db.x.add( {\"a\":1} )"), "{\"a\":1}");
  EXPECT_EQ(CommandUtils::sterilizeCommandList("db.x.add({\"a\":1}", "db.x.add({\"a\":1}"), "ERROR:Use valid command");
}

TEST(CommandUtils, PreProcessCommandExtractsQuotedListName) {
  EXPECT_EQ(CommandUtils::preProcessCommand("db.create(\"people\")"), "people");
  EXPECT_EQ(CommandUtils::preProcessCommand("db.create( \" people \" )"), "people");
  EXPECT_EQ(CommandUtils::preProcessCommand("db.create(people)"), "ERROR:Enclose list name in double quotes(\")");
  EXPECT_EQ(CommandUtils::preProcessCommand("db.create(\"people)"), "ERROR:Enclose list name in double quotes(\")");
  EXPECT_EQ(CommandUtils::preProcessCommand("db.create(\"\")"), "ERROR:Empty List Name ->db.create(\"\")");
  EXPECT_EQ(CommandUtils::preProcessCommand("db.create(\"  \")"), "ERROR:Empty List Name ->db.create(\"  \")");
}

TEST(CommandUtils, PreProcessListCommandRequiresJsonObject) {
  EXPECT_EQ(CommandUtils::preProcessListCommand("{\"a\":1}"), "{\"a\":1}");
  EXPECT_EQ(CommandUtils::preProcessListCommand("{}"), "{}");
  EXPECT_EQ(CommandUtils::preProcessListCommand("\"x\""), "ERROR:Add valid json object with {}");
  EXPECT_EQ(CommandUtils::preProcessListCommand("{\"a\":1"), "ERROR:Add valid json object with {}");
  EXPECT_EQ(CommandUtils::preProcessListCommand("[1]"), "ERROR:Add valid json object with {}");
  EXPECT_EQ(CommandUtils::preProcessListCommand(""), "ERROR:Add valid json object with {}");
}

TEST(CommandUtils, FindClosingParen) {
  EXPECT_EQ(CommandUtils::findClosingParen("(a)", 0), 2);
  EXPECT_EQ(CommandUtils::findClosingParen("x(a(b)c)y", 1), 7);          // nested
  EXPECT_EQ(CommandUtils::findClosingParen("(\"a)b\")", 0), 6);          // ) inside a string
  EXPECT_EQ(CommandUtils::findClosingParen("(\"a\\\")b\")", 0), 8);      // escaped quote inside a string
  EXPECT_EQ(CommandUtils::findClosingParen("(a", 0), -1);               // unbalanced
  EXPECT_EQ(CommandUtils::findClosingParen("(\"a)", 0), -1);             // unterminated string
  EXPECT_EQ(CommandUtils::findClosingParen("a)", 0), -1);               // not a ( at openIndex
  EXPECT_EQ(CommandUtils::findClosingParen("(a)", 5), -1);              // out of range
  EXPECT_EQ(CommandUtils::findClosingParen("(a)", -1), -1);
  EXPECT_EQ(CommandUtils::findClosingParen("", 0), -1);
}

TEST(CommandUtils, SplitQuotedArgs) {
  String args[3];
  EXPECT_EQ(CommandUtils::splitQuotedArgs("\"MAX\" , \"age\"", args, 3), 2);
  EXPECT_EQ(args[0], "MAX");
  EXPECT_EQ(args[1], "age");
  EXPECT_EQ(CommandUtils::splitQuotedArgs("\"a\",\"b\",\"c\"", args, 3), 3);
  EXPECT_EQ(args[2], "c");
  EXPECT_EQ(CommandUtils::splitQuotedArgs("  \" spaced \"  ", args, 3), 1);
  EXPECT_EQ(args[0], " spaced ");
  EXPECT_EQ(CommandUtils::splitQuotedArgs("\"\"", args, 3), 1);
  EXPECT_EQ(args[0], "");
  EXPECT_EQ(CommandUtils::splitQuotedArgs("", args, 3), 0);
  EXPECT_EQ(CommandUtils::splitQuotedArgs("   ", args, 3), 0);
  EXPECT_EQ(CommandUtils::splitQuotedArgs("\"a\" , \"b\" , \"c\" , \"d\"", args, 3), -1);   // too many
  EXPECT_EQ(CommandUtils::splitQuotedArgs("MAX , \"age\"", args, 3), -1);                 // unquoted
  EXPECT_EQ(CommandUtils::splitQuotedArgs("\"MAX\" \"age\"", args, 3), -1);               // missing comma
  EXPECT_EQ(CommandUtils::splitQuotedArgs("\"MAX\" , ", args, 3), -1);                     // trailing comma
  EXPECT_EQ(CommandUtils::splitQuotedArgs("\"MAX", args, 3), -1);                          // unterminated
  EXPECT_EQ(CommandUtils::splitQuotedArgs("\"a\" ; \"b\"", args, 3), -1);
}

TEST(CommandUtils, ParseQuotedCall) {
  String args[2];
  EXPECT_EQ(CommandUtils::parseQuotedCall("(\"MAX\" , \"age\").groupBy(\"x\")", args, 2), 15);
  EXPECT_EQ(args[0], "MAX");
  EXPECT_EQ(args[1], "age");
  EXPECT_EQ(CommandUtils::parseQuotedCall("(\"x\")", args, 1), 5);
  EXPECT_EQ(CommandUtils::parseQuotedCall("(\"x\")", args, 2), -1);        // wrong count
  EXPECT_EQ(CommandUtils::parseQuotedCall("()", args, 0), 2);
  EXPECT_EQ(CommandUtils::parseQuotedCall("()", args, 1), -1);
  EXPECT_EQ(CommandUtils::parseQuotedCall("\"x\"", args, 1), -1);         // no parentheses
  EXPECT_EQ(CommandUtils::parseQuotedCall("(\"x\"", args, 1), -1);        // unbalanced
  EXPECT_EQ(CommandUtils::parseQuotedCall("", args, 1), -1);
}
