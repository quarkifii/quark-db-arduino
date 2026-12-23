// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// The Arduino core's abstract network Client, as the real PubSubClient uses
// it. Replaces the inert test/mocks/Client.h in the live cloud build.
#ifndef QUARKDB_LIVE_CLIENT_H
#define QUARKDB_LIVE_CLIENT_H

#include <Arduino.h>
#include "IPAddress.h"

#ifndef pgm_read_byte_near
#define pgm_read_byte_near(p) (*reinterpret_cast<const uint8_t*>(p))
#endif

class Client : public Stream {
 public:
  virtual int connect(IPAddress ip, uint16_t port) = 0;
  virtual int connect(const char* host, uint16_t port) = 0;
  using Print::write;
  virtual void flush() = 0;
  virtual void stop() = 0;
  virtual uint8_t connected() = 0;
  virtual operator bool() = 0;
};

#endif
