// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Thread-safe Hamlib wrapper with a background poller for frequency/mode.
#pragma once
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/rig/serial_ptt.h"

struct s_rig;

namespace gtty {

struct RigModelInfo {
  int model;
  std::string mfg, name, version, status;
};

struct RigConfig {
  bool enabled = false;
  int model = 1;                 // Hamlib model number (1 = dummy, 2 = NET rigctl)
  std::string device;            // /dev/ttyUSB0 or host:port for model 2
  int baud = 0;                  // 0 = backend default
  std::string pttType = "RIG";   // RIG, DTR, RTS, NONE
  std::string pttDevice;         // serial device for DTR/RTS PTT (empty = rig device)
  int pollMs = 250;

  // DTR/RTS PTT on a port other than the rig's: gtty keys that line itself (SerialPtt),
  // whatever the rig backend is and whether or not the rig is connected.
  bool pttOnOwnPort() const {
    return (pttType == "DTR" || pttType == "RTS") && !pttDevice.empty() && pttDevice != device;
  }
};

struct RigState {
  bool connected = false;
  double freqHz = 0;
  std::string mode;
  int widthHz = 0;
  // Set in one poll only: the filter width that was asked for and that the rig did not
  // take. widthHz is what the rig has instead.
  int widthRefusedHz = 0;
  bool ptt = false;
  // IF shift as the rig reports it (RIG_LEVEL_IF). ifShiftKnown is false when the backend
  // cannot read it, so a control showing it has nothing to start from.
  int ifShiftHz = 0;
  bool ifShiftKnown = false;
  std::string error;
};

// Checks that a filter width that was set is the one the rig ends up with. Hamlib reports
// success whether or not the radio took the width, and for a while afterwards it (and a
// rigctld in between) answers from its cache with the width that was asked for. So the
// answer is only believed once that cache has expired.
class WidthCheck {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr std::chrono::milliseconds kSettle{1500};

  void asked(int hz, Clock::time_point now) { askedHz_ = hz; due_ = now + kSettle; }
  void cancel() { askedHz_ = 0; }
  // Call with each width read from the rig (0 = not known). Returns the width asked for
  // when the rig has settled on a different one, once; 0 otherwise.
  int polled(int reportedHz, Clock::time_point now) {
    if (askedHz_ <= 0 || now < due_) return 0;
    int asked = askedHz_;
    askedHz_ = 0;
    return reportedHz > 0 && reportedHz != asked ? asked : 0;
  }

 private:
  int askedHz_ = 0;
  Clock::time_point due_{};
};

// Holds an asynchronously requested dial frequency across stale RigControl polls
// until a poll reports the target (within 1 Hz) or a timeout elapses after the
// rig_set_freq call returns, and remembers the previous frequency to revert on failure.
class QsyHold {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr std::chrono::milliseconds kTimeout{2000};

  void request(double targetHz, double currentHz) {
    if (!targetHz_) revertHz_ = currentHz;
    targetHz_ = targetHz;
    inFlight_ = true;
  }

  std::optional<double> finished(double hz, bool ok, Clock::time_point now) {
    if (ok) revertHz_ = hz;
    if (!targetHz_ || std::fabs(*targetHz_ - hz) >= 0.5) return std::nullopt;
    inFlight_ = false;
    if (ok) {
      deadline_ = now + kTimeout;
      return std::nullopt;
    }
    auto rev = revertHz_;
    clear();
    return rev;
  }

  std::optional<double> polled(bool connected, double reportedHz, Clock::time_point now) {
    if (!targetHz_) return std::nullopt;
    if (!connected) {
      clear();
      return std::nullopt;
    }
    if (inFlight_) return targetHz_;
    if (std::fabs(reportedHz - *targetHz_) < 1.0 || now >= deadline_) {
      clear();
      return std::nullopt;
    }
    return targetHz_;
  }

  void clear() {
    targetHz_.reset();
    revertHz_.reset();
    inFlight_ = false;
  }

  bool active() const { return targetHz_.has_value(); }

 private:
  std::optional<double> targetHz_;
  std::optional<double> revertHz_;
  bool inFlight_ = false;
  Clock::time_point deadline_{};
};

class RigControl {
 public:
  RigControl();
  virtual ~RigControl();
  RigControl(const RigControl&) = delete;
  RigControl& operator=(const RigControl&) = delete;

  static std::vector<RigModelInfo> listModels();

  bool open(const RigConfig& cfg, std::string& err);
  // Opens the PTT port when cfg.pttOnOwnPort(); otherwise does nothing and returns true.
  // Independent of open(): the line can be keyed with rig control off or failed.
  bool openPttPort(const RigConfig& cfg, std::string& err);
  void close();   // the rig and the PTT port
  bool isOpen() const { return rig_ != nullptr; }
  // True when PTT is this object's to key: a PTT port is configured (setPtt() fails with
  // the reason if it could not be opened), or else the rig is open.
  bool canPtt() const { return ownPttPort_ || rig_ != nullptr; }
  // PTT is a DTR/RTS line on a serial port of its own, keyed here and not by the rig backend.
  bool ownsPttLine() const { return ownPttPort_; }
  const RigConfig& config() const { return cfg_; }

  RigState state() const;
  bool setFreq(double hz);
  // mode: Hamlib mode name (RTTY, RTTYR, USB, LSB, PKTUSB ...). width -1 = no change.
  virtual bool setMode(const std::string& mode, int widthHz = -1);
  // `issued`, if given, is called on this thread just before the keying command goes out
  // (not at all when there is nothing to key). The call itself returns when the backend
  // has answered, which can be long after the rig keyed: flrig confirms the change with
  // the rig before it answers.
  virtual bool setPtt(bool on, const std::function<void()>& issued = {});
  // Receiver filter: passband width in Hz for the current mode (rig_set_mode). True means
  // only that the command went out: a rig that then stays on another width is reported
  // by the poller in RigState::widthRefusedHz.
  bool setWidth(int hz);
  // IF shift in Hz (RIG_LEVEL_IF); hasIfShift() tells whether the backend supports it.
  bool setIfShift(int hz);
  bool hasIfShift() const;
  // Sends text through the rig's own keyer (Hamlib rig_send_morse). In RTTY/FSK
  // mode on Elecraft K3/K4/KX3 and Kenwood TS-890 this keys FSK directly.
  // In CW it sends Morse at the keyer's speed.
  virtual bool sendText(const std::string& text);
  virtual bool stopText();
  // The speed of the rig's CW keyer in words a minute (RIG_LEVEL_KEYSPD). keySpeed()
  // returns 0 when the rig does not tell.
  virtual bool setKeySpeed(int wpm);
  virtual int keySpeed();
  // The rig's keyer is a message memory that is written and then played (Yaesu FT-710:
  // KM1 and KY01, where Hamlib 4.6 sends a KY6 the rig refuses). Such a keyer takes one
  // message of kKeyerMessageMax characters at a time and not the next before it has
  // finished, and keys the transmitter itself through break-in: the rig's CAT PTT is a
  // key-down in CW, a bare carrier.
  virtual bool keyerPlaysMessages() const;
  static constexpr size_t kKeyerMessageMax = 50;
  // CW break-in (RIG_FUNC_FBKIN). breakIn() is 1 for on, 0 for off, -1 when the rig does
  // not tell.
  virtual bool setBreakIn(bool on);
  virtual int breakIn();

  std::function<void(const RigState&)> onState;  // called from the poller thread

 private:
  void pollLoop();
  void setError(const std::string& e);
  void readIfShift();   // with mu_ held

  void closeRig();
  bool sendRaw(const std::string& cmd);   // with mu_ held

  s_rig* rig_ = nullptr;
  SerialPtt pttPort_;
  bool ownPttPort_ = false;      // PTT is on pttPort_ (open or not), never on the rig
  std::string pttPortError_;
  RigConfig cfg_;
  mutable std::mutex mu_;      // guards rig_ calls and state_
  RigState state_;
  WidthCheck widthCheck_;
  std::thread poller_;
  std::atomic<bool> run_{false};
};

std::string bandForFrequency(double hz);

}  // namespace gtty
