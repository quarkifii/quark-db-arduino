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

// HTTP(S) client QuarkDB uses for cloud import/export tasks ("pushImport" and
// "pushExport", see sync/cloud_task.h). It is the boundary between the
// database and the network stack, like QuarkTransport is for MQTT.
// QuarkEspHttpClient.h implements it with the ESP8266/ESP32 HTTPClient;
// implement it yourself for any other stack (or a test double).
//
// Both calls are single, blocking HTTP requests for one chunk. QuarkDB calls
// them at most once per QuarkDB::processCloudTask(), so a chunk should be
// small enough to keep the MQTT connection alive meanwhile.
#ifndef QUARK_HTTP_CLIENT_H
#define QUARK_HTTP_CLIENT_H
#include <Arduino.h>

// getRange() result when the reply does not carry the requested range
// (Content-Range missing or starting elsewhere)
#define QUARK_HTTP_BAD_RANGE  -100

class QuarkHttpClient {
  public:
    virtual ~QuarkHttpClient() {}
    // GET `url` asking for the bytes from..to (inclusive) with an HTTP
    // "Range: bytes=from-to" header and HTTP Basic auth (none when `user` is
    // empty). The body is written to `out` ONLY when the reply is
    //   206 with "Content-Range: bytes from-x/total", or
    //   200 and from == 0 (the server ignored Range and sent everything).
    // Any other reply writes nothing, so `out` always holds a correct
    // prefix of the resource. *written receives the bytes written (a
    // connection lost mid-body leaves a shorter, still correct, prefix) and
    // *total the full resource size from Content-Range (or Content-Length
    // for a 200), -1 if unknown. Returns the HTTP status, QUARK_HTTP_BAD_RANGE,
    // or <= 0 when the request failed before a status was received.
    virtual int getRange(const char* url, const char* user, const char* pass,
                         size_t from, size_t to, Stream& out, size_t* written, long* total) = 0;
    // POST one chunk of a file of `total` bytes starting at `from`, with
    // "Content-Range: bytes from-(from+length-1)/total", Content-Type
    // application/octet-stream and HTTP Basic auth (none when `user` is
    // empty). Returns the HTTP status, or <= 0 when the request failed.
    virtual int postChunk(const char* url, const char* user, const char* pass,
                          size_t from, size_t total, const uint8_t* data, size_t length) = 0;
};

#endif
