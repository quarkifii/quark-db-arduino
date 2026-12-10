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

#include "command_utils.h"

// The part from the first "(" must start with "(" and end with ")"
String CommandUtils::sterilizeCommandPart(String tokStr) {
 String fullCommand = tokStr.substring(tokStr.indexOf("("));
 if(!fullCommand.startsWith("(") || fullCommand.lastIndexOf(")") != (int)fullCommand.length() - 1) {
  return "ERROR:Use valid command";
 }
 return "";
}
// Text between the first "(" and the last ")" once the shape is valid
String CommandUtils::sterilizeCommandList(String tokStr , String mainRefCommand) {
 String error = sterilizeCommandPart(tokStr);
 if(error != "") {
  return error;
 }
 String commandList = mainRefCommand.substring(mainRefCommand.indexOf("(") + 1, mainRefCommand.lastIndexOf(")"));
 commandList.trim();
 return commandList;
}
// Preprocess command to create and delete list: the quoted list name
String CommandUtils::preProcessCommand(String command) {
  String listName = command.substring(command.indexOf("(") + 1, command.lastIndexOf(")"));
  listName.trim();
  if (!listName.startsWith("\"") || listName.lastIndexOf("\"") != (int)listName.length() - 1) {
    return "ERROR:Enclose list name in double quotes(\")";
  }
  String fList = listName.substring(listName.indexOf("\"") + 1, listName.lastIndexOf("\""));
  fList.trim();
  if (fList.length() == 0) {
    return "ERROR:Empty List Name ->" + command;
  }
  return fList;
}
// Preprocess command to perform list specific operations: the json object
String CommandUtils::preProcessListCommand(String commandList) {
  if (!commandList.startsWith("{") || commandList.lastIndexOf("}") != (int)commandList.length() - 1) {
    return "ERROR:Add valid json object with {}";
  }
  String json = commandList.substring(commandList.indexOf("{"), commandList.lastIndexOf("}")) + "}";
  json.trim();
  return json;
}
// Index of the ")" closing the "(" at openIndex, skipping parentheses inside
// json strings such as {"name":"a(b)"}. -1 when unbalanced.
int CommandUtils::findClosingParen(const String& command, int openIndex) {
  if (openIndex < 0 || openIndex >= (int)command.length() || command[openIndex] != '(') {
    return -1;
  }
  int depth = 0;
  bool inString = false;
  for (int i = openIndex; i < (int)command.length(); i++) {
    char c = command[i];
    if (inString) {
      if (c == '\\') {
        i++;
      } else if (c == '"') {
        inString = false;
      }
      continue;
    }
    if (c == '"') {
      inString = true;
    } else if (c == '(') {
      depth++;
    } else if (c == ')') {
      depth--;
      if (depth == 0) {
        return i;
      }
    }
  }
  return -1;
}
// Splits the inside of a call such as "MAX" , "age" into its double quoted
// arguments. Returns the number of arguments, -1 when malformed or when
// there are more than maxArgs.
int CommandUtils::splitQuotedArgs(const String& argList, String* args, int maxArgs) {
  int count = 0;
  unsigned int i = 0;
  unsigned int length = argList.length();
  while (true) {
    while (i < length && isspace((unsigned char)argList[i])) i++;
    if (i >= length) {
      // Nothing (or nothing after a comma) is only fine for an empty list
      return count == 0 ? 0 : -1;
    }
    if (argList[i] != '"') {
      return -1;
    }
    unsigned int start = ++i;
    while (i < length && argList[i] != '"') i++;
    if (i >= length || count >= maxArgs) {
      return -1;
    }
    args[count++] = argList.substring(start, i);
    i++;
    while (i < length && isspace((unsigned char)argList[i])) i++;
    if (i >= length) {
      return count;
    }
    if (argList[i] != ',') {
      return -1;
    }
    i++;
  }
}
// Parses a call "(...)" at the start of text into its quoted arguments.
// Returns the index just after the closing ")" or -1 when malformed or the
// argument count differs from expectedArgs.
int CommandUtils::parseQuotedCall(const String& text, String* args, int expectedArgs) {
  int close = findClosingParen(text, 0);
  if (close < 0) {
    return -1;
  }
  String argList = text.substring(1, close);
  if (splitQuotedArgs(argList, args, expectedArgs) != expectedArgs) {
    return -1;
  }
  return close + 1;
}
// Splits the argument list of db.xxx(...) into values. Each argument is
// either a string in double quotes or a bare word such as true/false;
// quoted[i] tells which. Returns the argument count, or -1 on a syntax error.
int CommandUtils::parseArguments(const String& command, String* values, bool* quoted, int maxArguments) {
  String argList = command.substring(command.indexOf("(") + 1, command.lastIndexOf(")"));
  argList.trim();
  int count = 0;
  unsigned int pos = 0;
  while (pos < argList.length()) {
    if (count == maxArguments) {
      return -1;
    }
    char c = argList[pos];
    if (c == '"') {
      int closing = argList.indexOf('"', pos + 1);
      if (closing < 0) {
        return -1;
      }
      values[count] = argList.substring(pos + 1, closing);
      quoted[count] = true;
      pos = closing + 1;
    } else {
      int comma = argList.indexOf(',', pos);
      unsigned int end = comma < 0 ? argList.length() : (unsigned int)comma;
      values[count] = argList.substring(pos, end);
      values[count].trim();
      quoted[count] = false;
      if (values[count].length() == 0) {
        return -1;
      }
      pos = end;
    }
    count++;
    // Only whitespace may follow, then a comma or the end
    while (pos < argList.length() && isspace((unsigned char)argList[pos])) {
      pos++;
    }
    if (pos < argList.length()) {
      if (argList[pos] != ',') {
        return -1;
      }
      pos++;
      while (pos < argList.length() && isspace((unsigned char)argList[pos])) {
        pos++;
      }
      if (pos == argList.length()) {
        return -1;
      }
    }
  }
  return count;
}
// Parses a bare true/false argument; returns an error message or ""
String CommandUtils::parseBoolArgument(String value, bool* result) {
  value.toLowerCase();
  if (value == "true") {
    *result = true;
    return "";
  }
  if (value == "false") {
    *result = false;
    return "";
  }
  return "ERROR:Use true or false for the compact flag ->" + value;
}
