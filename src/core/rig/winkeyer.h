// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// CW keying through a K1EL WinKeyer (WK2, WK3 and what speaks their host protocol) on a
// serial port: 1200 baud, eight data bits, two stop bits, DTR on and RTS off.
// Protocol, from K1EL's WinKeyer3 IC Interface & Operation Manual (rev 1.3):
//   <00><02>  host open: the keyer answers with its version, and nothing may be sent before
//   <00><03>  host close: back to its standalone settings
//   <02><nn>  speed in WPM          <0A>  clear the buffer, and end Tune
//   <0B><nn>  key down (01) or up   <0E><nn>  mode register: bit 2 echoes each character sent
// Text goes as ASCII in capitals; the keyer makes the code, and reads some punctuation as
// prosigns (winKeyerText()). It writes back, unasked: a status byte (110x xxxx) when its
// state changes (bit 0 XOFF: its buffer of 160 is more than two thirds full; bit 1: the
// paddle has broken in; bit 2: busy sending), a speed pot byte (10xx xxxx), and with the
// echo on each character as it has been sent.
//
// The keyer goes by those answers: it keeps a few characters ahead of what has gone out,
// reports a character sent when the keyer says so, and the text over when the keyer is no
// longer busy. A character not reported long after it was due is taken as sent, so that
// one lost byte does not hold the transmission. When the paddle breaks in the keyer drops
// what it had been given, and so does this.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace gtty {

// `text` as the keyer takes it: capitals, a line end as a space, and of the punctuation
// what it has a code or a prosign for: `<` is AR, `>` SK, `=` BT, `(` KN, `[` AS.
inline std::string winKeyerText(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (unsigned char c : text) {
    if (c == '\r') continue;
    if (c == '\n' || c == '\t') c = ' ';
    if (c >= 'a' && c <= 'z') c = static_cast<unsigned char>(c - 'a' + 'A');
    const bool ok = c == ' ' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                    std::string("\"$'()+,-./:;<=>?@[").find(static_cast<char>(c)) != std::string::npos;
    if (ok) out.push_back(static_cast<char>(c));
  }
  return out;
}

class WinKeyer {
 public:
  WinKeyer() = default;
  ~WinKeyer();
  WinKeyer(const WinKeyer&) = delete;
  WinKeyer& operator=(const WinKeyer&) = delete;

  // Opens the port and returns. The keyer is opened on the keyer's thread, which takes a
  // moment (and seconds with one that restarts when its port is opened): ready() says when
  // that is done, failed() that no keyer answered or the port has gone.
  bool open(const std::string& device, std::string& err);
  void close();   // what is being sent is dropped, and the keyer returns to standalone
  bool isOpen() const { return fd_ >= 0; }
  const std::string& device() const { return device_; }
  bool ready() const { return ready_.load(); }
  bool failed() const { return failed_.load(); }
  int version() const { return version_.load(); }   // as the keyer gave it: 23 is WK2, 30 and up WK3
  std::string takeError() {
    std::lock_guard<std::mutex> lk(mu_);
    std::string e;
    e.swap(error_);
    return e;
  }

  void setSpeed(int wpm);                 // 5..99
  bool sendText(const std::string& s);    // of winKeyerText()
  // Drop what has not gone out, here and in the keyer, in the middle of a character if need be.
  void clear();
  void tune(bool on);                     // key down until tune(false) or clear(); the keyer ends it after 100 s
  // Characters the keyer has not sent yet.
  size_t pending() const { return pending_.load(); }
  // The keyer is sending, or has something to send.
  bool busy() const { return busy_.load(); }

  std::function<void(const std::string&)> onCharsSent;   // from the keyer thread, as the keyer reports them

 private:
  static constexpr size_t kMaxQueue = 1 << 14;
  void loop();
  void wake();
  void setError(const std::string& e) { std::lock_guard<std::mutex> lk(mu_); error_ = e; }

  int fd_ = -1;
  int wakeRd_ = -1, wakeWr_ = -1;
  std::string device_;
  std::thread thread_;
  std::atomic<bool> run_{false};
  std::atomic<bool> ready_{false};
  std::atomic<bool> failed_{false};
  std::atomic<bool> busy_{false};
  std::atomic<bool> clearReq_{false};
  std::atomic<int> tuneReq_{-1};      // 1 / 0: asked for, not yet told to the keyer
  std::atomic<int> speedReq_{0};      // WPM asked for
  std::atomic<int> version_{0};
  std::atomic<size_t> pending_{0};

  mutable std::mutex mu_;
  std::deque<char> queue_;     // mu_
  size_t inFlight_ = 0;        // written to the keyer, not yet sent (mu_)
  std::string error_;          // mu_
};

}  // namespace gtty
