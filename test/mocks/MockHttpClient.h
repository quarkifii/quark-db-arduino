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

// Host-side double of an HTTP(S) server reached through QuarkHttpClient,
// used by the cloud import/export task tests. Nothing touches the network:
// tests publish files for download, read back what was uploaded, require
// HTTP Basic credentials and inject failures with the helpers below. It
// follows the QuarkHttpClient contract exactly (see src/QuarkHttpClient.h):
// a body is only written for 206, or 200 at offset 0.
#ifndef QUARKDB_MOCK_HTTP_CLIENT_H
#define QUARKDB_MOCK_HTTP_CLIENT_H

#include <Arduino.h>
#include <QuarkHttpClient.h>

#include <map>
#include <string>
#include <vector>

class MockHttpClient : public QuarkHttpClient {
 public:
  struct Request {
    std::string method;  // "GET" or "POST"
    std::string url;
    std::string user;
    std::string pass;
    size_t from = 0;
    size_t to = 0;       // GET: requested last byte; POST: from + length - 1
    size_t total = 0;    // POST: Content-Range total
    int status = 0;      // what the mock answered
  };

  // ---- QuarkHttpClient ----
  int getRange(const char* url, const char* user, const char* pass, size_t from, size_t to, Stream& out,
               size_t* written, long* total) override {
    *written = 0;
    *total = -1;
    Request request = record("GET", url, user, pass, from, to, 0);
    int status = answerGet(url, user, pass, from, to, out, written, total);
    requests_.back().status = status;
    (void)request;
    return status;
  }

  int postChunk(const char* url, const char* user, const char* pass, size_t from, size_t total, const uint8_t* data,
                size_t length) override {
    record("POST", url, user, pass, from, length > 0 ? from + length - 1 : from, total);
    int status = answerPost(url, user, pass, from, total, data, length);
    requests_.back().status = status;
    return status;
  }

  // ---- test helpers ----
  void reset() { *this = MockHttpClient(); }
  // A file served at url (GET with Range)
  void serve(const std::string& url, const std::string& content) { files_[url] = content; }
  // Every request must carry these Basic credentials, else 401
  void requireAuth(const std::string& user, const std::string& pass) {
    authUser_ = user;
    authPass_ = pass;
    authRequired_ = true;
  }
  // The next `count` requests fail with `status` (<= 0: connection error)
  void failNext(int count, int status) { failCount_ = count; failStatus_ = status; }
  // Answer GET with 200 and the whole file, as servers without Range support do
  void ignoreRange(bool ignore = true) { ignoreRange_ = ignore; }
  // Leave Content-Length out of 200 replies (chunked transfer encoding)
  void omitLength(bool omit = true) { omitLength_ = omit; }
  // Report "bytes a-b/*" in 206 replies
  void hideTotal(bool hide = true) { hideTotal_ = hide; }
  // Report this total instead of the real file size
  void lieAboutTotal(long total) { fakeTotal_ = total; }
  // Answer 206 with a Content-Range starting elsewhere than asked
  void shiftRange(bool shift = true) { shiftRange_ = shift; }
  // Connection drops after this many body bytes of the next GET (-1: off)
  void dropAfter(long bytes) { dropAfter_ = bytes; }
  // Status for successful uploads (default 200)
  void setUploadStatus(int status) { uploadStatus_ = status; }

  const std::vector<Request>& requests() const { return requests_; }
  size_t requestCount(const std::string& method) const {
    size_t n = 0;
    for (auto& r : requests_) n += r.method == method ? 1 : 0;
    return n;
  }
  // Bytes uploaded to url, assembled at their Content-Range offsets
  std::string uploaded(const std::string& url) const {
    auto it = uploads_.find(url);
    return it == uploads_.end() ? std::string() : it->second;
  }
  // Content-Range total the last upload to url declared
  size_t uploadTotal(const std::string& url) const {
    auto it = uploadTotals_.find(url);
    return it == uploadTotals_.end() ? 0 : it->second;
  }

 private:
  Request record(const char* method, const char* url, const char* user, const char* pass, size_t from, size_t to,
                 size_t total) {
    Request r;
    r.method = method;
    r.url = url ? url : "";
    r.user = user ? user : "";
    r.pass = pass ? pass : "";
    r.from = from;
    r.to = to;
    r.total = total;
    requests_.push_back(r);
    return r;
  }

  // Common failure checks: injected failure, credentials
  bool rejected(const char* user, const char* pass, int* status) {
    if (failCount_ > 0) {
      failCount_--;
      *status = failStatus_;
      return true;
    }
    if (authRequired_ && (authUser_ != (user ? user : "") || authPass_ != (pass ? pass : ""))) {
      *status = 401;
      return true;
    }
    return false;
  }

  int answerGet(const char* url, const char* user, const char* pass, size_t from, size_t to, Stream& out,
                size_t* written, long* total) {
    int status = 0;
    if (rejected(user, pass, &status)) return status;
    auto it = files_.find(url);
    if (it == files_.end()) return 404;
    const std::string& content = it->second;
    long size = fakeTotal_ >= 0 ? fakeTotal_ : static_cast<long>(content.size());
    size_t first = from;
    size_t last = to;
    if (ignoreRange_) {
      if (from != 0) return 200;  // whole file again: the contract says write nothing
      first = 0;
      last = content.empty() ? 0 : content.size() - 1;
      *total = omitLength_ ? -1 : size;
      status = 200;
    } else {
      if (from >= content.size()) return 416;
      if (shiftRange_) return QUARK_HTTP_BAD_RANGE;
      if (last >= content.size()) last = content.size() - 1;
      *total = hideTotal_ ? -1 : size;
      status = 206;
    }
    size_t length = content.empty() ? 0 : last - first + 1;
    bool dropped = false;
    if (dropAfter_ >= 0 && static_cast<size_t>(dropAfter_) < length) {
      length = static_cast<size_t>(dropAfter_);
      dropped = true;
    }
    dropAfter_ = -1;
    *written = out.write(reinterpret_cast<const uint8_t*>(content.data() + first), length);
    if (dropped) return -3;  // like HTTPC_ERROR_CONNECTION_LOST after part of the body
    return status;
  }

  int answerPost(const char* url, const char* user, const char* pass, size_t from, size_t total, const uint8_t* data,
                 size_t length) {
    int status = 0;
    if (rejected(user, pass, &status)) return status;
    std::string& target = uploads_[url];
    if (target.size() < from + length) target.resize(from + length);
    target.replace(from, length, reinterpret_cast<const char*>(data), length);
    uploadTotals_[url] = total;
    return uploadStatus_;
  }

  std::map<std::string, std::string> files_;
  std::map<std::string, std::string> uploads_;
  std::map<std::string, size_t> uploadTotals_;
  std::vector<Request> requests_;
  std::string authUser_;
  std::string authPass_;
  bool authRequired_ = false;
  int failCount_ = 0;
  int failStatus_ = 500;
  bool ignoreRange_ = false;
  bool omitLength_ = false;
  bool hideTotal_ = false;
  long fakeTotal_ = -1;
  bool shiftRange_ = false;
  long dropAfter_ = -1;
  int uploadStatus_ = 200;
};

#endif
