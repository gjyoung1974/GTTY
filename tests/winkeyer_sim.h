// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// A K1EL WinKeyer on the master side of a pseudo-terminal, as its host protocol is
// described in K1EL's WinKeyer3 IC Interface & Operation Manual (rev 1.3): host open and
// close, the speed, the mode register's serial echo, clear buffer, key immediate, a
// buffer of 160 with XOFF above two thirds, and the status bytes on every change. It
// sends at `speedup` times the speed it is set to. Written from the manual and not from a
// keyer: what a real one does differently is not here.
#pragma once
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "core/modem/cw.h"

class WinKeyerSim {
 public:
  struct Options {
    double speedup = 20;     // it sends this many times faster than its speed setting
    int version = 31;
    bool answers = true;     // false: nothing is there to answer host open
    bool silent = false;     // opens, and then writes neither echoes nor status bytes
  };
  struct Seen {
    bool hostOpen = false;
    int opens = 0, closes = 0, clears = 0;
    int wpm = 0;             // 0: the speed pot's
    int mode = -1;           // the mode register, once it has been set
    int tuneOn = 0, tuneOff = 0;
    bool keyDown = false;
    std::string sent;        // the characters it has keyed, in order
    size_t maxFill = 0;      // the most its buffer held
    int overflows = 0;       // characters that found the buffer full
    int unknown = 0;         // command bytes the manual does not have, or sent while closed
  };

  WinKeyerSim() {}
  explicit WinKeyerSim(Options o) : opt_(o) {}
  ~WinKeyerSim() { close(); }

  bool open() {
    master_ = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (master_ < 0 || grantpt(master_) != 0 || unlockpt(master_) != 0) return false;
    device_ = ptsname(master_);
    slave_ = ::open(device_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (slave_ < 0) return false;
    termios tio{};
    tcgetattr(slave_, &tio);
    cfmakeraw(&tio);
    tcsetattr(slave_, TCSANOW, &tio);
    run_ = true;
    thread_ = std::thread([this] { pump(); });
    return true;
  }
  void close() {
    if (run_.exchange(false) && thread_.joinable()) thread_.join();
    if (slave_ >= 0) ::close(slave_);
    if (master_ >= 0) ::close(master_);
    slave_ = master_ = -1;
  }
  void unplug() { close(); }
  // The operator touches the paddle: the keyer drops its buffer and says so.
  void paddle() { paddle_.store(true); }

  const std::string& device() const { return device_; }
  Seen seen() const { std::lock_guard<std::mutex> lk(mu_); return seen_; }

 private:
  using Clock = std::chrono::steady_clock;

  void write1(uint8_t b) {
    if (opt_.silent) return;
    (void)!::write(master_, &b, 1);
  }
  void status() {
    uint8_t s = 0xC0;
    if (buf_.size() > 106) s |= 0x01;
    if (breakIn_) s |= 0x02;
    if (sending_ || !buf_.empty()) s |= 0x04;
    if (seen_.keyDown) s |= 0x08;
    if (s != lastStatus_) { lastStatus_ = s; write1(s); }
  }
  // How many bytes follow a command byte.
  static int args(uint8_t c) {
    switch (c) {
      case 0x01: case 0x02: case 0x03: case 0x06: case 0x09: case 0x0B: case 0x0C: case 0x0D: case 0x0E:
      case 0x10: case 0x11: case 0x12: case 0x14: case 0x17: case 0x18: case 0x19: case 0x1A: case 0x1C: case 0x1D: return 1;
      case 0x04: case 0x1B: return 2;
      case 0x05: return 3;
      case 0x0F: return 15;
      case 0x07: case 0x08: case 0x0A: case 0x13: case 0x15: case 0x16: case 0x1E: case 0x1F: return 0;
      default: return -1;
    }
  }
  void command(const std::string& c) {
    const uint8_t op = static_cast<uint8_t>(c[0]);
    if (op == 0x00) {
      const uint8_t sub = static_cast<uint8_t>(c[1]);
      if (sub == 0x02) {
        ++seen_.opens;
        if (!opt_.answers) return;
        seen_.hostOpen = true;
        uint8_t v = static_cast<uint8_t>(opt_.version);
        (void)!::write(master_, &v, 1);
      } else if (sub == 0x03) {
        ++seen_.closes;
        seen_.hostOpen = false;
        buf_.clear();
        sending_ = false;
      } else {
        ++seen_.unknown;
      }
      return;
    }
    if (!seen_.hostOpen) { ++seen_.unknown; return; }
    switch (op) {
      case 0x02: seen_.wpm = static_cast<uint8_t>(c[1]); break;
      case 0x0A:
        ++seen_.clears;
        buf_.clear();
        sending_ = false;
        seen_.keyDown = false;
        break;
      case 0x0B:
        seen_.keyDown = c[1] != 0;
        ++(seen_.keyDown ? seen_.tuneOn : seen_.tuneOff);
        break;
      case 0x0E: seen_.mode = static_cast<uint8_t>(c[1]); break;
      default: break;
    }
  }
  void pump() {
    std::string cmd;       // a command and what has come of its arguments
    int need = 0;
    Clock::time_point charEnd;
    while (run_.load()) {
      pollfd p{master_, POLLIN, 0};
      ::poll(&p, 1, 2);
      char in[256];
      ssize_t n = ::read(master_, in, sizeof in);
      std::lock_guard<std::mutex> lk(mu_);
      for (ssize_t i = 0; i < n; ++i) {
        const uint8_t b = static_cast<uint8_t>(in[i]);
        if (!cmd.empty()) {
          cmd.push_back(static_cast<char>(b));
          // An admin command's own argument: echo test takes one more.
          if (cmd.size() == 2 && static_cast<uint8_t>(cmd[0]) == 0x00 && b == 0x04) ++need;
          if (--need > 0) continue;
          command(cmd);
          cmd.clear();
        } else if (b == 0x00) {
          cmd.assign(1, static_cast<char>(b));
          need = 1;
        } else if (b < 0x20) {
          const int a = args(b);
          if (a < 0) { ++seen_.unknown; continue; }
          cmd.assign(1, static_cast<char>(b));
          need = a;
          if (a == 0) { command(cmd); cmd.clear(); }
        } else if (!seen_.hostOpen) {
          ++seen_.unknown;
        } else if (buf_.size() >= 160) {
          ++seen_.overflows;
        } else {
          buf_.push_back(static_cast<char>(b));
          seen_.maxFill = std::max(seen_.maxFill, buf_.size());
        }
      }
      auto now = Clock::now();
      if (paddle_.exchange(false)) {
        buf_.clear();
        sending_ = false;
        breakIn_ = true;
        status();
        breakIn_ = false;
      }
      if (sending_ && now >= charEnd) {
        sending_ = false;
        seen_.sent.push_back(current_);
        if (seen_.mode >= 0 && (seen_.mode & 0x04)) write1(static_cast<uint8_t>(current_));
      }
      if (!sending_ && !buf_.empty() && !seen_.keyDown) {
        current_ = buf_.front();
        buf_.pop_front();
        const double wpm = (seen_.wpm > 0 ? seen_.wpm : 20) * opt_.speedup;
        double sec = current_ == ' ' ? 4 * 1.2 / wpm : gtty::morseSeconds(std::string(1, current_), wpm);
        if (sec <= 0) sec = 12 * 1.2 / wpm;   // a prosign
        charEnd = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(sec));
        sending_ = true;
      }
      status();
    }
  }

  Options opt_;
  int master_ = -1, slave_ = -1;
  std::string device_;
  std::thread thread_;
  std::atomic<bool> run_{false};
  std::atomic<bool> paddle_{false};
  mutable std::mutex mu_;
  Seen seen_;
  std::deque<char> buf_;
  bool sending_ = false, breakIn_ = false;
  char current_ = 0;
  uint8_t lastStatus_ = 0;
};
