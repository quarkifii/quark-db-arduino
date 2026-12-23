// Copyright (c) 2024-2026 Quarkifi Technologies Pvt Ltd
// SPDX-License-Identifier: MIT
// See LICENSE at the repository root for the full license text.

// WiFiClient over a POSIX TCP socket: in the live cloud build the device's
// only non-mocked hardware is the network.
#ifndef QUARKDB_LIVE_WIFICLIENT_H
#define QUARKDB_LIVE_WIFICLIENT_H

#include <Client.h>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

class WiFiClient : public Client {
 public:
  WiFiClient() {}
  ~WiFiClient() override { stop(); }
  WiFiClient(const WiFiClient&) = delete;
  WiFiClient& operator=(const WiFiClient&) = delete;

  int connect(IPAddress ip, uint16_t port) override {
    std::string host = std::to_string(ip[0]) + "." + std::to_string(ip[1]) + "." + std::to_string(ip[2]) + "." + std::to_string(ip[3]);
    return connect(host.c_str(), port);
  }
  int connect(const char* host, uint16_t port) override {
    stop();
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    int rc = getaddrinfo(host, std::to_string(port).c_str(), &hints, &found);
    if (rc != 0) {
      error_ = gai_strerror(rc);
      return 0;
    }
    for (addrinfo* a = found; a && fd_ < 0; a = a->ai_next) tryConnect(a);
    freeaddrinfo(found);
    return fd_ >= 0;
  }

  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* data, size_t n) override {
    size_t done = 0;
    while (fd_ >= 0 && done < n) {
      ssize_t w = ::send(fd_, data + done, n - done, MSG_NOSIGNAL);
      if (w > 0) {
        keep(sentBytes_, reinterpret_cast<const char*>(data) + done, static_cast<size_t>(w));
        done += static_cast<size_t>(w);
      } else if (w < 0 && errno == EINTR) {
        continue;
      } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && wait(fd_, POLLOUT, kTimeoutMs)) {
        continue;
      } else {
        ended(w == 0 ? "sending stalled" : std::string("sending failed: ") + strerror(errno));
      }
    }
    return done;
  }
  using Print::write;

  // Waits up to 1 ms for data, so PubSubClient's polling loops do not spin
  int available() override {
    if (pos_ == in_.size()) fill(1);
    return static_cast<int>(in_.size() - pos_);
  }
  int read() override { return available() ? static_cast<unsigned char>(in_[pos_++]) : -1; }
  int peek() override { return available() ? static_cast<unsigned char>(in_[pos_]) : -1; }
  void flush() override {}
  void stop() override {
    ended("closed by this side");
    in_.clear();
    pos_ = 0;
  }
  // Like the ESP cores: still connected while received data is unread
  uint8_t connected() override {
    if (pos_ == in_.size()) fill(0);
    return fd_ >= 0 || pos_ < in_.size();
  }
  operator bool() override { return fd_ >= 0; }

  // Why the last connect() failed
  const std::string& error() const { return error_; }
  // Who ended the current or last connection, and when
  std::string link() const {
    if (fd_ >= 0) return "connection open for " + seconds() + ", last data received " + since(lastIn_) + " ago";
    return ended_.empty() ? "never connected" : ended_;
  }
  // The first bytes of the current or last connection, as they were on the wire
  const std::string& sentBytes() const { return sentBytes_; }
  const std::string& receivedBytes() const { return receivedBytes_; }

 private:
  static void keep(std::string& log, const char* data, size_t n) {
    if (log.size() < 4096) log.append(data, n);
  }
  static constexpr int kTimeoutMs = 10000;

  static bool wait(int fd, short events, int ms) {
    pollfd p{fd, events, 0};
    return poll(&p, 1, ms) > 0;
  }
  void tryConnect(const addrinfo* a) {
    int fd = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC, a->ai_protocol);
    if (fd < 0) {
      error_ = strerror(errno);
      return;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    int err = ::connect(fd, a->ai_addr, a->ai_addrlen) == 0 ? 0 : errno;
    if (err == EINPROGRESS) {
      err = ETIMEDOUT;
      if (wait(fd, POLLOUT, kTimeoutMs)) {
        socklen_t len = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
      }
    }
    if (err != 0) {
      error_ = strerror(err);
      ::close(fd);
      return;
    }
    int on = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    fd_ = fd;
    opened_ = lastIn_ = Clock::now();
    sentBytes_.clear();
    receivedBytes_.clear();
  }
  void fill(int ms) {
    if (fd_ < 0) return;
    if (!wait(fd_, POLLIN, ms)) return;
    char buf[4096];
    ssize_t n = ::recv(fd_, buf, sizeof(buf), 0);
    if (n > 0) {
      in_.assign(buf, static_cast<size_t>(n));
      pos_ = 0;
      lastIn_ = Clock::now();
      keep(receivedBytes_, buf, static_cast<size_t>(n));
    } else if (n == 0) {
      ended("closed by the server");
    } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
      ended(std::string("connection failed: ") + strerror(errno));
    }
  }
  using Clock = std::chrono::steady_clock;
  static std::string since(Clock::time_point t) {
    char text[32];
    snprintf(text, sizeof(text), "%.2f s", std::chrono::duration<double>(Clock::now() - t).count());
    return text;
  }
  std::string seconds() const { return since(opened_); }
  void ended(const std::string& why) {
    if (fd_ < 0) return;
    ended_ = why + " " + seconds() + " after connecting, " + since(lastIn_) + " after the last data from the server";
    ::close(fd_);
    fd_ = -1;
  }

  Clock::time_point opened_, lastIn_;
  std::string ended_, sentBytes_, receivedBytes_;

  int fd_ = -1;
  std::string in_, error_;
  size_t pos_ = 0;
};

#endif
