// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// The part of the Arduino IPAddress class the real PubSubClient needs.
#ifndef QUARKDB_LIVE_IPADDRESS_H
#define QUARKDB_LIVE_IPADDRESS_H

#include <Arduino.h>

class IPAddress {
 public:
  IPAddress() {}
  IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) : bytes_{a, b, c, d} {}
  uint8_t operator[](int i) const { return bytes_[i]; }

 private:
  uint8_t bytes_[4] = {0, 0, 0, 0};
};

#endif
