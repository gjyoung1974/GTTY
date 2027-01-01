// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// MainWindow: the fldigi-compatible XML-RPC server.
#include "main_window_impl.h"

#include <atomic>
#include <memory>

namespace gtty {

// ------------------------------------------------- fldigi-compatible XML-RPC

namespace {
struct RpcCall {
  enum class State { Pending, Running, Cancelled };
  MainWindow* self;
  std::string method;
  std::vector<xmlrpc::Value> params;
  std::promise<xmlrpc::Value> promise;
  xmlrpc::Value (MainWindow::*dispatch)(const std::string&, const std::vector<xmlrpc::Value>&);
  std::shared_ptr<std::atomic<State>> state =
      std::make_shared<std::atomic<State>>(State::Pending);
};
}  // namespace

void MainWindow::deferRpcUntilFirstFrame() {
  // Listen only once the window has painted its first frame. Until then the main loop
  // can be busy for seconds on a slow machine (software GL on riscv64/loong64, issue #77):
  // a request that arrived then waited the 3 s in rpcHandler() and failed with "gtty did
  // not respond". The first tick is no sign of readiness, since ticks outrank painting.
  // A logger that connects early is refused, which it already reads as "not running yet".
  g_signal_connect(window_, "realize", G_CALLBACK(+[](GtkWidget* w, gpointer p) {
    auto* self = static_cast<MainWindow*>(p);
    GdkFrameClock* clock = gtk_widget_get_frame_clock(w);
    if (!clock || self->rpcAllowed_) return;
    self->rpcPaintClock_ = clock;
    self->rpcPaintId_ = g_signal_connect(clock, "after-paint", G_CALLBACK(+[](GdkFrameClock*, gpointer q) {
      static_cast<MainWindow*>(q)->allowRpc();
    }), self);
  }), this);
  // Should no frame ever be painted (an unmapped window), do not stay silent for good.
  rpcFallbackId_ = g_timeout_add_seconds(15, +[](gpointer p) -> gboolean {
    auto* self = static_cast<MainWindow*>(p);
    self->rpcFallbackId_ = 0;
    self->allowRpc();
    return G_SOURCE_REMOVE;
  }, this);
}

void MainWindow::allowRpc() {
  if (rpcPaintClock_) { g_signal_handler_disconnect(rpcPaintClock_, rpcPaintId_); rpcPaintClock_ = nullptr; }
  if (rpcFallbackId_) { g_source_remove(rpcFallbackId_); rpcFallbackId_ = 0; }
  if (rpcAllowed_) return;
  rpcAllowed_ = true;
  openRpc();
}

void MainWindow::openRpc() {
  if (!rpcAllowed_) return;   // settings applied before the first frame: allowRpc() opens it
  // Called whenever settings are applied (Preferences closing, profile switch). Restart the
  // server only if its own settings changed: stopping it drops the clients' connections, and
  // a request in flight then waits for this (main) thread, which is waiting in stop() for the
  // server thread, until the request times out with "gtty did not respond" (issue #67).
  std::string at = settings_.rpcEnabled ? settings_.rpcBind + ":" + std::to_string(settings_.rpcPort) : "";
  if (at == rpcOpenAt_ && rpc_.running() == !at.empty()) return;
  rpc_.stop();
  rpcOpenAt_.clear();
  if (at.empty()) return;
  rpc_.setHandler([this](const std::string& m, const std::vector<xmlrpc::Value>& p) { return rpcHandler(m, p); });
  std::string err;
  if (!rpc_.start(settings_.rpcBind, static_cast<uint16_t>(settings_.rpcPort), err)) toast("XML-RPC: " + err);
  else rpcOpenAt_ = at;
}

xmlrpc::Value MainWindow::rpcHandler(const std::string& method, const std::vector<xmlrpc::Value>& params) {
  // Runs on the server thread: hop to the GTK main loop and wait for the answer.
  auto* call = new RpcCall{this, method, params, {}, &MainWindow::rpcDispatch};
  auto fut = call->promise.get_future();
  auto state = call->state;
  g_idle_add_full(G_PRIORITY_DEFAULT, +[](gpointer p) -> gboolean {
    auto* c = static_cast<RpcCall*>(p);
    try {
      auto pending = RpcCall::State::Pending;
      if (!c->state->compare_exchange_strong(pending, RpcCall::State::Running)) {
        delete c;
        return G_SOURCE_REMOVE;
      }
      // A logger's request that arrives while the window is closing must not touch widgets.
      if (c->self->closing_) throw std::runtime_error("gtty is closing");
      c->promise.set_value((c->self->*(c->dispatch))(c->method, c->params));
    }
    catch (...) { c->promise.set_exception(std::current_exception()); }
    delete c;
    return G_SOURCE_REMOVE;
  }, call, nullptr);
  if (fut.wait_for(std::chrono::seconds(3)) != std::future_status::ready) {
    auto pending = RpcCall::State::Pending;
    if (state->compare_exchange_strong(pending, RpcCall::State::Cancelled))
      throw std::runtime_error("gtty did not respond; queued request cancelled");
    throw std::runtime_error("gtty did not respond; request outcome unknown, do not retry TX");
  }
  return fut.get();
}

// What the fldigi methods (core/net/fldigi_rpc) read and act on, in terms of the window.
class MainWindow::RpcHost : public FldigiHost {
 public:
  explicit RpcHost(MainWindow& w) : w_(w) {
    liveTimer_ = g_timeout_add_full(G_PRIORITY_HIGH, 100, +[](gpointer p) -> gboolean {
      auto& self = *static_cast<RpcHost*>(p);
      if (!self.w_.closing_ && self.w_.fldigi_) self.w_.fldigi_->pollLive();
      return G_SOURCE_CONTINUE;
    }, this, nullptr);
  }
  ~RpcHost() override { g_source_remove(liveTimer_); }

  ModemMode mode() const override { return w_.settings_.rxMode; }
  bool setMode(ModemMode m) override { return w_.setModem(m); }
  double rttyShiftHz() const override { return w_.settings_.rtty.shift; }
  double afcRangeHz() const override {
    const auto& s = w_.settings_;
    return isOlivia(s.rxMode) ? modemWidthHz(s.rxMode) / 4 : w_.audioMode() ? w_.rx_.pskConfig().afcRangeHz : s.afcRangeHz;
  }
  double carrierHz(bool tracked) const override {
    if (w_.audioMode()) return tracked ? w_.tunedAudioHz() : w_.settings_.pskCarrierHz;
    return w_.settings_.rtty.centerFreq() + (tracked ? w_.primaryAfc_ : 0.0);
  }
  void setCarrier(double hz) override {
    if (w_.audioMode()) { w_.setPskCarrier(hz, true); return; }
    auto& r = w_.settings_.rtty;
    const double half = r.shift / 2.0;
    r.markFreq = std::round(r.reverse ? hz + half : hz - half);
    w_.applyRttyParams(true);
  }
  bool afc() const override { return w_.settings_.afc; }
  void setAfc(bool on) override { w_.settings_.afc = on; w_.applyRttyParams(false); w_.syncControlsFromSettings(); }
  double squelch() const override { return w_.settings_.squelch; }
  void setSquelch(double level) override {
    w_.settings_.squelch = static_cast<float>(std::clamp(level, 0.0, 1.0));
    w_.applyRttyParams(false); w_.syncControlsFromSettings();
  }
  bool reverse() const override { return w_.settings_.rtty.reverse; }
  void setReverse(bool on) override { w_.settings_.rtty.setReversed(on); w_.applyRttyParams(true); w_.syncControlsFromSettings(); }

  double dialHz() const override { return w_.dialFreqHz(); }
  void setDial(double hz) override { w_.setDial(hz); }
  bool upperSideband() const override { return w_.rigState_.connected && !w_.lsbLike(); }
  std::string rigName() const override {
    if (!w_.rig_.isOpen()) return "none";
    for (const auto& mi : RigControl::listModels()) if (mi.model == w_.settings_.rig.model) return mi.mfg + " " + mi.name;
    return "rig";
  }
  std::string rigMode() const override { return w_.rigState_.connected ? w_.rigState_.mode : "RTTY"; }
  void setRigMode(const std::string& mode) override { w_.queueRigMode(mode); }
  int rigBandwidthHz() const override { return w_.rigState_.connected && w_.rigState_.widthHz > 0 ? w_.rigState_.widthHz : 0; }
  double notchHz() const override { return w_.notches_.empty() ? 0.0 : w_.notches_[0]; }
  void setNotch(double hz) override {
    w_.notches_.clear();
    if (hz > 0) w_.toggleNotch(hz); else w_.clearNotches();
  }

  bool transmitting() const override { return w_.tx_.transmitting(); }
  void startTx() override { w_.startTx(); }
  void stopTx() override { w_.stopTxNow(); }
  void abortTx() override { w_.abortTx(); }
  void runMacro(int index) override { w_.runMacro(index); }
  int macroCount() const override { return static_cast<int>(w_.activeMacros().size()); }
  const std::string& rxText() const override { return w_.rxTextLog_; }
  void clearRx() override { w_.clearRx(); w_.rxTextLog_.clear(); }
  void addTx(const std::string& text) override { w_.insertLoggerTxText(text); }
  void clearTx() override { w_.clearUnsentTx(); }
  bool hasUnsentTx() const override { return !w_.unsentTxText().empty(); }
  void transmitContestText(const std::string& text) override {
    transmitText(text);
    w_.rxWhenTxEmpty_ = true;
  }
  std::string loggerTxInhibitReason() const override {
    return gtty::loggerTxInhibitReason(w_.tx_.config(), w_.rig_.ownsPttLine(), w_.engine_.outputOpen(),
                                      w_.settings_.rig.enabled, w_.rig_.isOpen());
  }
  std::string loggerTxContext() const override { return w_.settings_.profile; }
  bool txStopping() const override { return w_.tx_.stopping(); }
  size_t pendingTx() const override { return w_.tx_.pending(); }
  void startLiveText(const std::string& text) override {
    savedAutoRx_ = w_.settings_.autoRx;
    savedProfile_ = w_.settings_.profile;
    holdingLive_ = true;
    w_.settings_.autoRx = false;
    transmitText(text);
  }
  void appendLiveText(const std::string& text) override {
    w_.insertTxText(text);
    w_.sendPendingTxText(true);
  }
  void endLiveText() override {
    w_.sendPendingTxText(true);
    w_.tx_.stopTx();  // finish queued text; the transmitter's tick releases PTT
  }
  void releaseLiveHold() override {
    if (!holdingLive_) return;
    holdingLive_ = false;
    if (w_.settings_.profile == savedProfile_) w_.settings_.autoRx = savedAutoRx_;
    savedProfile_.clear();
  }
  std::string contestClicks(const std::string& cursor) const override { return w_.contestClicks_.read(cursor); }

  std::string field(Field f) const override {
    if (f == Field::Locator) return w_.ctx_.grid;
    if (f == Field::Qth) return w_.ctx_.qth;
    return gtk_editable_get_text(GTK_EDITABLE(entry(f)));
  }
  void setField(Field f, const std::string& value) override {
    if (f == Field::Locator) w_.ctx_.grid = value;
    else if (f == Field::Qth) w_.ctx_.qth = value;
    else gtk_editable_set_text(GTK_EDITABLE(entry(f)), value.c_str());
  }
  int serial() const override { return gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w_.serialSpin_)); }
  void setSerial(int n) override { gtk_spin_button_set_value(GTK_SPIN_BUTTON(w_.serialSpin_), n); }
  double signalHz() const override {
    return w_.audioMode() ? w_.audioMarkRadioFrequency(w_.tunedAudioHz())   // the carrier's
                          : markRadioFrequency(w_.dialFreqHz(), w_.rigState_.connected ? w_.rigState_.mode : "", w_.lsbLike(),
                                               w_.activeRtty().markFreq, w_.primaryAfc_);
  }
  void clearLog() override { w_.clearQsoFields(); }

 private:
  void transmitText(const std::string& text) {
    const auto inhibited = loggerTxInhibitReason();
    if (!inhibited.empty()) throw std::runtime_error(inhibited);
    w_.rxWhenTxEmpty_ = false;
    w_.startTx();
    if (!w_.tx_.transmitting() || w_.tx_.stopping())
      throw std::runtime_error("Could not start transmitter; do not retry automatically");
    const auto& tx = w_.tx_.config();
    if (w_.rig_.ownsPttLine() && !(tx.method == TxConfig::Method::TinyFsk && tx.tinyfskPtt)) {
      const auto ptt = w_.rig_.state();
      if (!ptt.ptt) throw std::runtime_error("Could not assert GTTY PTT: " + ptt.error);
    }
    w_.insertTxText(text);
    w_.sendPendingTxText(true);
  }
  GtkWidget* entry(Field f) const {
    switch (f) {
      case Field::Name: return w_.nameEntry_;
      case Field::RstIn: return w_.rstREntry_;
      case Field::RstOut: return w_.rstSEntry_;
      case Field::Exchange: return w_.exchEntry_;
      default: return w_.callEntry_;
    }
  }
  MainWindow& w_;
  guint liveTimer_ = 0;
  bool holdingLive_ = false, savedAutoRx_ = false;
  std::string savedProfile_;
};

xmlrpc::Value MainWindow::rpcDispatch(const std::string& m, const std::vector<xmlrpc::Value>& p) {
  if (!fldigi_) {
    rpcHost_ = std::make_unique<RpcHost>(*this);
    fldigi_ = std::make_unique<FldigiRpc>(*rpcHost_);
  }
  return fldigi_->call(m, p);
}

}  // namespace gtty
