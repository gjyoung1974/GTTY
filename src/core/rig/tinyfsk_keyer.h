// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// FSK keying and hardware PTT through a TinyFSK v1.1.0 adapter (9600 8N1).
// Protocol: '[' starts TX, ']' ends it when the adapter's buffer has run out, '\\' ends it
// at once and drops the buffer, '~4'/'~5'/'~7' set the speed (45.45/50/75 baud), '~0'/'~1'
// the mark/space polarity and '~?' asks for both. The text goes as ASCII: the adapter
// makes the Baudot codes and the shifts.
//
// The adapter answers: it writes each character back as it starts sending it, and
// "cmd:" when a transmission has ended. The keyer goes by those answers: it keeps only a
// few characters ahead of what has gone out (the firmware reads one byte at a time into a
// 64-byte buffer and stops reading while it keys PTT), reports a character sent when the
// adapter says so, and a transmission over when the adapter says so. An adapter that says
// nothing is driven by the clock instead.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "core/rtty_params.h"

namespace gtty {

// `text` as the adapter can take it: upper case, a line end as CR LF, and nothing the
// firmware would read as a command ('[', ']', '\\', '~') or cannot look up (control
// characters, anything outside ASCII: its table ends at 126).
inline std::string tinyFskText(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 2);
  for (unsigned char c : text) {
    if (c == '\n') { out += "\r\n"; continue; }
    if (c < 0x20 || c > 0x7e) continue;
    if (c >= 'a' && c <= 'z') c = static_cast<unsigned char>(c - 'a' + 'A');
    switch (c) {
      case '[': case '{': c = '('; break;
      case ']': case '}': c = ')'; break;
      case '\\': case '|': c = '/'; break;
      case '~': c = '?'; break;
      default: break;
    }
    out.push_back(static_cast<char>(c));
  }
  return out;
}

class TinyFskKeyer {
 public:
  TinyFskKeyer() = default;
  ~TinyFskKeyer();
  TinyFskKeyer(const TinyFskKeyer&) = delete;
  TinyFskKeyer& operator=(const TinyFskKeyer&) = delete;

  // Opens the port and returns. An adapter that resets when its port is opened is given
  // time to start, and the speed and polarity are set, on the keyer's thread: ready()
  // says when that is done.
  bool open(const std::string& device, const RttyParams& p, bool invert, std::string& err);
  void close();   // a transmission in progress is aborted
  bool isOpen() const { return fd_ >= 0; }
  const std::string& device() const { return device_; }
  bool ready() const { return ready_.load(); }
  // The port has failed (the adapter was unplugged): open it again.
  bool failed() const { return failed_.load(); }
  // What went wrong since the last call, or nothing.
  std::string takeError() {
    std::lock_guard<std::mutex> lk(mu_);
    std::string e;
    e.swap(error_);
    return e;
  }

  // Sent to the adapter when it is not transmitting, and only what differs from what it
  // reports: the firmware writes each change to its EEPROM. The same settings again are
  // not asked about again: the window gives them at the start of every transmission, and
  // the adapter's answer takes 0.4 s at 9600 baud, with PTT waiting for it.
  void setParams(const RttyParams& p, bool invert) {
    if (reqBaud_.load() == p.baud && reqInvert_.load() == invert) return;
    reqBaud_.store(p.baud);
    reqInvert_.store(invert);
    paramsVersion_.fetch_add(1);
    wake();
  }

  void start() {   // key, and send what is queued
    if (fd_ >= 0) {
      active_.store(true);
      wake();
    }
  }
  // Send what is queued, then end the transmission.
  // The window says so on every tick until the keyer is done, and that must stay: the keyer
  // forgets the flush once it is idle, and text queued after that waits for the next stop().
  // Only one that changes something wakes the thread.
  void stop() {
    bool wasFlushing = flush_.exchange(true);
    bool wasActive = active_.exchange(false);
    if (!wasFlushing || wasActive) wake();
  }
  // Drop what has not gone out, in the queue and in the adapter. The adapter can only do
  // that by ending the transmission: it is started again if start() still holds.
  void cancel() {
    {
      std::lock_guard<std::mutex> lk(mu_);
      queue_.clear();
      pending_.store(inFlight_);
    }
    abortReq_.store(true);
    wake();
  }
  void abort() {   // cancel, and end the transmission at once
    active_.store(false);
    flush_.store(false);
    cancel();
  }
  bool active() const { return active_.load(); }
  // The adapter is transmitting, or about to.
  bool busy() const { return busy_.load(); }

  // One character of tinyFskText().
  bool sendChar(char c) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      if (queue_.size() >= kMaxQueue) return false;
      queue_.push_back(c);
      pending_.store(queue_.size() + inFlight_);
    }
    wake();
    return true;
  }
  // Characters the adapter has not started to send.
  size_t pending() const { return pending_.load(); }
  void clearQueue() {
    std::lock_guard<std::mutex> lk(mu_);
    queue_.clear();
    pending_.store(inFlight_);
  }

  std::function<void(char)> onCharSent;                 // from the keyer thread, as the character starts
  std::function<void(const std::string&)> onCharsSent;  // batched version of onCharSent, if set

 private:
  static constexpr size_t kMaxQueue = 1 << 14;
  void loop();
  void wake();   // the keyer thread out of its wait: something it waits on has changed
  void setError(const std::string& e) { std::lock_guard<std::mutex> lk(mu_); error_ = e; }

  int fd_ = -1;
  int wakeRd_ = -1, wakeWr_ = -1;   // a pipe: wake() writes to it, the keyer thread waits on it
  std::string device_;
  std::thread thread_;
  std::atomic<bool> run_{false};
  std::atomic<bool> ready_{false};
  std::atomic<bool> failed_{false};
  std::atomic<bool> active_{false};
  std::atomic<bool> flush_{false};
  std::atomic<bool> busy_{false};
  std::atomic<bool> abortReq_{false};
  std::atomic<size_t> pending_{0};

  std::atomic<double> reqBaud_{45.45};
  std::atomic<bool> reqInvert_{false};
  std::atomic<int> paramsVersion_{0};

  mutable std::mutex mu_;
  std::deque<char> queue_;     // mu_
  size_t inFlight_ = 0;        // written to the adapter, not yet started (mu_)
  std::string error_;          // mu_
};

}  // namespace gtty
