// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The fldigi XML-RPC methods loggers call (CQRLOG, TLF, Not1MM, ...), answered from
// whatever implements FldigiHost. The window does; the tests use a stand-in, so the
// method table is exercised without a display.
#pragma once
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/modem/modem_mode.h"
#include "core/net/xmlrpc_server.h"

namespace gtty {

struct TxConfig;
std::string loggerTxInhibitReason(const TxConfig& config, bool ownsPttLine, bool outputOpen,
                                  bool catEnabled, bool catOpen);

// What the methods read and act on. All calls come on the thread FldigiRpc::call() is
// made on: the window's main loop.
class FldigiHost {
 public:
  virtual ~FldigiHost() = default;

  // The modem.
  virtual ModemMode mode() const = 0;
  virtual bool setMode(ModemMode m) = 0;
  virtual double rttyShiftHz() const = 0;
  virtual double afcRangeHz() const = 0;          // of the mode in use
  // fldigi's carrier: the middle of the RTTY tone pair, the PSK carrier, the middle of
  // Olivia's band. As set, or with `tracked` where AFC has the signal.
  virtual double carrierHz(bool tracked) const = 0;
  virtual void setCarrier(double hz) = 0;
  virtual bool afc() const = 0;
  virtual void setAfc(bool on) = 0;
  virtual double squelch() const = 0;             // 0 (off) .. 1
  virtual void setSquelch(double level) = 0;
  virtual bool reverse() const = 0;
  virtual void setReverse(bool on) = 0;

  // The radio.
  virtual double dialHz() const = 0;
  virtual void setDial(double hz) = 0;
  virtual bool upperSideband() const = 0;
  virtual std::string rigName() const = 0;        // "none" without a rig
  virtual std::string rigMode() const = 0;
  virtual void setRigMode(const std::string& mode) = 0;
  virtual int rigBandwidthHz() const = 0;         // 0 when unknown
  virtual double notchHz() const = 0;             // the first notch, 0 for none
  virtual void setNotch(double hz) = 0;           // that one notch, or none for 0

  // Transmit and receive.
  virtual bool transmitting() const = 0;
  virtual void startTx() = 0;
  virtual void stopTx() = 0;                      // main.rx: after the current character
  virtual void abortTx() = 0;
  virtual void runMacro(int index) = 0;
  virtual int macroCount() const = 0;
  virtual const std::string& rxText() const = 0;  // everything received this session
  virtual void clearRx() = 0;
  virtual void addTx(const std::string& text) = 0;
  virtual void clearTx() = 0;
  virtual bool hasUnsentTx() const = 0;
  virtual void transmitContestText(const std::string& text) = 0;
  // Why a live session is refused: a configuration with CAT side effects or without
  // GTTY-owned PTT. Empty when there is nothing against it. Not asked for gtty.transmit_text.
  virtual std::string loggerTxInhibitReason() const = 0;
  virtual std::string loggerTxContext() const = 0;  // active configuration/profile
  virtual bool txStopping() const = 0;
  virtual size_t pendingTx() const = 0;           // queued/in-flight modem text
  virtual void startLiveText(const std::string& text) = 0;
  virtual void appendLiveText(const std::string& text) = 0;
  virtual void endLiveText() = 0;                 // asynchronous drain, never wait
  virtual void releaseLiveHold() = 0;
  virtual std::string contestClicks(const std::string& cursor) const = 0;

  // The log row.
  enum class Field { Call, Name, RstIn, RstOut, Exchange, Locator, Qth };
  virtual std::string field(Field f) const = 0;
  virtual void setField(Field f, const std::string& value) = 0;
  virtual int serial() const = 0;
  virtual void setSerial(int n) = 0;
  virtual double signalHz() const = 0;            // radio frequency of the station tuned in: its mark, or its carrier
  virtual void clearLog() = 0;
};

class FldigiRpc {
 public:
  using Clock = std::chrono::steady_clock;
  using Now = std::function<Clock::time_point()>;
  static constexpr auto liveIdleLimit = std::chrono::seconds(10);
  static constexpr auto liveTxLimit = std::chrono::seconds(120);
  explicit FldigiRpc(FldigiHost& host, Now now = [] { return Clock::now(); })
      : host_(host), now_(std::move(now)) {}
  // Throws std::runtime_error for a method gtty does not have, or an argument it cannot use.
  xmlrpc::Value call(const std::string& method, const std::vector<xmlrpc::Value>& params);
  // Every method answered, as system.listMethods gives them.
  static const std::vector<std::string>& methods();
  // Owner-thread timer, also checked before each RPC. Not a hardware watchdog.
  void pollLive();

 private:
  enum class Live { None, Sending, Draining };
  void releaseLive();
  FldigiHost& host_;
  Now now_;
  Live live_ = Live::None;
  std::string liveContext_;
  Clock::time_point liveStarted_{};
  std::optional<Clock::time_point> liveEmptySince_;
  std::string rigName_;   // a logger may name the rig (rig.set_name)
};

}  // namespace gtty
