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

// Helpers shared by the command line parsers: checking the shape of a
// command and pulling its arguments out of the text
#ifndef QUARK_DB_COMMAND_UTILS_H
#define QUARK_DB_COMMAND_UTILS_H
#include <Arduino.h>

class CommandUtils {
  public:
    static String sterilizeCommandPart(String tokStr);
    static String sterilizeCommandList(String tokStr, String mainRefCommand);
    static String preProcessCommand(String command);
    static String preProcessListCommand(String commandList);
    static int findClosingParen(const String& command, int openIndex);
    static int splitQuotedArgs(const String& argList, String* args, int maxArgs);
    static int parseQuotedCall(const String& text, String* args, int expectedArgs);
    static int parseArguments(const String& command, String* values, bool* quoted, int maxArguments);
    static String parseBoolArgument(String value, bool* result);
};

#endif
