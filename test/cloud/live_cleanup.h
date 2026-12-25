// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// Takes the tests' lists out of the cloud again.
//  - each test drops its lists when it ends and asks until the cloud confirms
//    that they are gone (LiveCloudTest::TearDown)
//  - what could not be dropped (connection closed, slow cloud) is tried again
//    after the last test
//  - every name is noted in a file before it is used, so lists of a run that
//    was stopped or crashed are dropped when the next run starts
#ifndef QUARKDB_LIVE_CLEANUP_H
#define QUARKDB_LIVE_CLEANUP_H

#include <PubSubClient.h>

#include <set>
#include <string>

class LiveCleanup {
 public:
  // The test is going to use this list
  static void noteList(const std::string& list);
  // Drops the lists and removes the confirmed ones from the set. Gives up when
  // the cloud did not answer anything for patienceMs. Takes over the client's callback.
  static bool dropLists(PubSubClient& mqtt, std::set<std::string>& lists, unsigned long patienceMs);
  // Before the first test: lists earlier runs on the same topics left behind
  static void dropLeftovers();
  // After the last test: whatever is still noted. False if some are left
  static bool finish();
};

#endif
