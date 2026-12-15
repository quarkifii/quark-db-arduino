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

// QuarkHttpClient implementation on top of the ESP8266 / ESP32 core
// HTTPClient, for cloud import/export tasks over HTTPS.
//
// This header is not included by QuarkDB.h so sketches that do not use
// cloud tasks do not pull in the HTTP and TLS stacks:
//
//   #include <QuarkDB.h>
//   #include <QuarkEspHttpClient.h>
//
//   QuarkEspHttpClient http;          // TLS without certificate check
//   // http.setCACert(rootCaPem);     // optional: verify the server
//   quarkDB.enableSync(&transport, syncConfig);
//   quarkDB.enableCloudTasks(&http);
//   ... in loop(): quarkDB.processCloudTask();
//
// By default the server certificate is NOT verified (setInsecure()): the
// traffic is encrypted but a man in the middle is not detected. Pass the
// server's root CA with setCACert() to verify it.
#ifndef QUARK_ESP_HTTP_CLIENT_H
#define QUARK_ESP_HTTP_CLIENT_H
#include <Arduino.h>
#include "QuarkHttpClient.h"
#if defined(ESP8266)
#include <ESP8266HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecureBearSSL.h>
#elif defined(ESP32)
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#else
#error "QuarkEspHttpClient supports ESP8266 and ESP32 only"
#endif

class QuarkEspHttpClient : public QuarkHttpClient {
  private:
#if defined(ESP8266)
    BearSSL::WiFiClientSecure secureClient;
    BearSSL::X509List* trustAnchors = nullptr;
#else
    WiFiClientSecure secureClient;
#endif
    WiFiClient plainClient;
    uint16_t timeoutMs = 15000;

    bool begin(HTTPClient& http, const char* url, const char* user, const char* pass) {
      bool ok = strncmp(url, "https://", 8) == 0 ? http.begin(secureClient, url) : http.begin(plainClient, url);
      if (!ok) {
        return false;
      }
      http.setTimeout(timeoutMs);
      http.setReuse(false);
      if (user != nullptr && user[0] != '\0') {
        http.setAuthorization(user, pass != nullptr ? pass : "");
      }
      return true;
    }

    // "bytes 0-2047/12345" -> first 0, total 12345 ("*" -> -1)
    static bool parseContentRange(const String& header, long* first, long* total) {
      if (!header.startsWith("bytes ")) {
        return false;
      }
      int dash = header.indexOf('-');
      int slash = header.indexOf('/');
      if (dash < 0 || slash < dash) {
        return false;
      }
      *first = header.substring(6, dash).toInt();
      String size = header.substring(slash + 1);
      *total = size == "*" ? -1 : size.toInt();
      return true;
    }

  public:
    QuarkEspHttpClient() {
      secureClient.setInsecure();
    }
    ~QuarkEspHttpClient() {
#if defined(ESP8266)
      delete trustAnchors;
#endif
    }
    // Verify the server against this PEM root CA (kept by pointer on ESP32,
    // so it must stay valid). Without it the certificate is not checked.
    void setCACert(const char* rootCaPem) {
#if defined(ESP8266)
      delete trustAnchors;
      trustAnchors = new BearSSL::X509List(rootCaPem);
      secureClient.setTrustAnchors(trustAnchors);
#else
      secureClient.setCACert(rootCaPem);
#endif
    }
    void setTimeout(uint16_t ms) {
      timeoutMs = ms;
    }
    // Direct access, e.g. for BearSSL setBufferSizes() on ESP8266 when the
    // server supports TLS max fragment length negotiation
#if defined(ESP8266)
    BearSSL::WiFiClientSecure& getSecureClient() { return secureClient; }
#else
    WiFiClientSecure& getSecureClient() { return secureClient; }
#endif

    int getRange(const char* url, const char* user, const char* pass,
                 size_t from, size_t to, Stream& out, size_t* written, long* total) override {
      *written = 0;
      *total = -1;
      HTTPClient http;
      if (!begin(http, url, user, pass)) {
        return -1;
      }
      const char* keys[] = {"Content-Range"};
      http.collectHeaders(keys, 1);
      http.addHeader("Range", "bytes=" + String((unsigned long)from) + "-" + String((unsigned long)to));
      int status = http.GET();
      if (status == 206) {
        long first = -1;
        if (!parseContentRange(http.header("Content-Range"), &first, total) || first != (long)from) {
          http.end();
          return QUARK_HTTP_BAD_RANGE;
        }
      } else if (status == 200 && from == 0) {
        *total = http.getSize();  // -1 for chunked transfer encoding
      } else {
        http.end();
        return status;
      }
      // A negative result is an error (connection lost, flash full) after
      // part of the body may already be written; the caller measures what
      // reached its file and asks again from there
      int result = http.writeToStream(&out);
      *written = result > 0 ? (size_t)result : 0;
      http.end();
      return result < 0 ? result : status;
    }

    int postChunk(const char* url, const char* user, const char* pass,
                  size_t from, size_t total, const uint8_t* data, size_t length) override {
      HTTPClient http;
      if (!begin(http, url, user, pass)) {
        return -1;
      }
      http.addHeader("Content-Type", "application/octet-stream");
      http.addHeader("Content-Range", "bytes " + String((unsigned long)from) + "-" +
                                      String((unsigned long)(from + length - 1)) + "/" + String((unsigned long)total));
      int status = http.POST(const_cast<uint8_t*>(data), length);
      http.end();
      return status;
    }
};

#endif
