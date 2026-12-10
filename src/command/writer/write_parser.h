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

// Command line parser for the write commands: create/delete list, add,
// update and delete records
#ifndef QUARK_DB_WRITE_PARSER_H
#define QUARK_DB_WRITE_PARSER_H
#include "../../writer/write_processor.h"
#include "../../utils/db_utils.h"
#include <Arduino.h>

class WriteCommandParser {
  private:
    DBUtils* dbUtils;
    DBWriteProcessor* writeProcessor;
    String parseSingleListNameCommand(String command, String* listName);
  public:
    WriteCommandParser();
    ~WriteCommandParser();
    WriteCommandParser(const WriteCommandParser&) = delete;
    WriteCommandParser& operator=(const WriteCommandParser&) = delete;
    void init(DBWriteProcessor* writeProcessor);
    String processAdd(String listName , String jsonString);
    String processUpdate(String listName , String updateCommand);
    String processDelete(String listName, String filter);
    String processCreate(String listName, bool isCompact = false);
    String processCreateTimedList(String listName);
    String processDeleteList(String listName);
    String processCreateCommand(String command);
    String processCreateTimedListCommand(String command);
    String processDeleteCommand(String command);
    String processImportList(String command);
    String processImportAll(String command);
};

#endif
