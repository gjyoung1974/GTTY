// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The fldigi XML-RPC methods against a stand-in for the window: what each returns, what
// it asks of the host, and that every method system.listMethods names is answered.
#include <csignal>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/net/fldigi_rpc.h"
#include "core/net/contest_clicks.h"
#include "core/transmitter.h"
#include "check.h"

using namespace gtty;
using V = xmlrpc::Value;

namespace {

struct FakeHost : FldigiHost {
  ModemMode mode_ = ModemMode::Rtty;
  double shift = 170, carrier = 2210, afcOffset = 0, dial = 14080000, squelchLevel = 0, notch = 0;
  bool afcOn = true, rev = false, tx = false, usb = false, haveRig = false;
  std::string rigModeName = "RTTY", rx = "CQ CQ DE W1AW K", txText;
  std::string fields[7];
  int serialNo = 1, macro = -1, logCleared = 0, aborted = 0;
  ContestClicks clicks;
  std::string inhibit;
  std::string profile = "Default";
  bool catEnabled = false, catOpen = false;
  bool stopping = false, hold = false, failStart = false, throwStart = false;
  int starts = 0, ends = 0, dialChanges = 0, modeChanges = 0;
  size_t pendingChars = 0;

  ModemMode mode() const override { return mode_; }
  bool setMode(ModemMode m) override { mode_ = m; return true; }
  double rttyShiftHz() const override { return shift; }
  double afcRangeHz() const override { return 60; }
  double carrierHz(bool tracked) const override { return carrier + (tracked ? afcOffset : 0); }
  void setCarrier(double hz) override { carrier = hz; }
  bool afc() const override { return afcOn; }
  void setAfc(bool on) override { afcOn = on; }
  double squelch() const override { return squelchLevel; }
  void setSquelch(double level) override { squelchLevel = level; }
  bool reverse() const override { return rev; }
  void setReverse(bool on) override { rev = on; }
  double dialHz() const override { return dial; }
  void setDial(double hz) override { dial = hz; ++dialChanges; }
  bool upperSideband() const override { return usb; }
  std::string rigName() const override { return haveRig ? "Yaesu FT-710" : "none"; }
  std::string rigMode() const override { return rigModeName; }
  void setRigMode(const std::string& m) override { rigModeName = m; ++modeChanges; }
  int rigBandwidthHz() const override { return haveRig ? 500 : 0; }
  double notchHz() const override { return notch; }
  void setNotch(double hz) override { notch = hz; }
  bool transmitting() const override { return tx; }
  void startTx() override { tx = true; }
  void stopTx() override { tx = false; }
  void abortTx() override { tx = false; stopping = false; txText.clear(); pendingChars = 0; ++aborted; }
  void runMacro(int index) override { macro = index; }
  int macroCount() const override { return 12; }
  const std::string& rxText() const override { return rx; }
  void clearRx() override { rx.clear(); }
  void addTx(const std::string& text) override { txText += text; }
  void clearTx() override { txText.clear(); }
  bool hasUnsentTx() const override { return !txText.empty(); }
  void transmitContestText(const std::string& text) override {
    ++starts;
    if (throwStart) throw std::runtime_error("start failed");
    if (!failStart) { txText = text; tx = true; }
  }
  std::string loggerTxInhibitReason() const override {
    if (!inhibit.empty()) return inhibit;
    return gtty::loggerTxInhibitReason(TxConfig{}, true, true, catEnabled, catOpen);
  }
  std::string loggerTxContext() const override { return profile; }
  bool txStopping() const override { return stopping; }
  size_t pendingTx() const override { return pendingChars + txText.size(); }
  void startLiveText(const std::string& text) override { hold = true; transmitContestText(text); }
  void appendLiveText(const std::string& text) override { txText += text; }
  void endLiveText() override { stopping = true; ++ends; }
  void releaseLiveHold() override { hold = false; }
  std::string contestClicks(const std::string& cursor) const override { return clicks.read(cursor); }
  std::string field(Field f) const override { return fields[static_cast<int>(f)]; }
  void setField(Field f, const std::string& v) override { fields[static_cast<int>(f)] = v; }
  int serial() const override { return serialNo; }
  void setSerial(int n) override { serialNo = n; }
  double signalHz() const override { return dial - 2125; }
  void clearLog() override { ++logCleared; for (auto& f : fields) f.clear(); }
};

bool throws(FldigiRpc& rpc, const std::string& m, const std::vector<V>& p = {}) {
  try { rpc.call(m, p); } catch (const std::exception&) { return true; }
  return false;
}

struct InteropHost : FakeHost {
  bool returningToRx = false;
  FldigiRpc::Clock::time_point consumed{};
  std::string receivedText;

  void transmitContestText(const std::string& text) override {
    FakeHost::transmitContestText(text);
    receivedText += text;
    returningToRx = true;
  }
  void startLiveText(const std::string& text) override {
    FakeHost::startLiveText(text);
    returningToRx = false;
  }
  void appendLiveText(const std::string& text) override {
    FakeHost::appendLiveText(text);
    receivedText += text;
  }
  void endLiveText() override {
    FakeHost::endLiveText();
    returningToRx = true;
  }
  void tick() {
    if (!tx) return;
    const auto now = FldigiRpc::Clock::now();
    if (now - consumed < std::chrono::milliseconds(25)) return;
    consumed = now;
    if (!txText.empty()) txText.erase(0, 1);
    if (returningToRx && txText.empty()) { tx = false; stopping = false; }
  }
};

volatile std::sig_atomic_t interopStopped = 0;

int interopServer(const std::string& portText) {
  size_t used = 0;
  int port = 0;
  try { port = std::stoi(portText, &used); } catch (...) {}
  if (used != portText.size() || port < 1 || port > 65535) {
    std::fprintf(stderr, "Expected TCP port 1..65535\n");
    return 2;
  }
  InteropHost host;
  FldigiRpc rpc(host);
  std::mutex mutex;
  xmlrpc::Server server;
  server.setHandler([&](const std::string& method, const std::vector<V>& params) {
    std::lock_guard<std::mutex> lock(mutex);
    if (method == "test.received_text") return V::string(host.receivedText);
    return rpc.call(method, params);
  });
  std::string error;
  if (!server.start("127.0.0.1", static_cast<uint16_t>(port), error)) {
    std::fprintf(stderr, "XML-RPC: %s\n", error.c_str());
    return 1;
  }
  std::signal(SIGINT, +[](int) { interopStopped = 1; });
  std::signal(SIGTERM, +[](int) { interopStopped = 1; });
  std::printf("READY 127.0.0.1:%d (fake modem/PTT, no RF)\n", port);
  std::fflush(stdout);
  while (!interopStopped) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      host.tick();
      rpc.pollLive();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  server.stop();
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string(argv[1]) == "--interop-server") return interopServer(argv[2]);
  if (argc != 1) {
    std::fprintf(stderr, "Usage: %s [--interop-server PORT]\n", argv[0]);
    return 2;
  }
  FakeHost h;
  FldigiRpc rpc(h);
  auto S = [&](const std::string& m, const std::vector<V>& p = {}) { return rpc.call(m, p).asString(); };
  auto I = [&](const std::string& m, const std::vector<V>& p = {}) { return rpc.call(m, p).asInt(); };
  auto D = [&](const std::string& m, const std::vector<V>& p = {}) { return rpc.call(m, p).asDouble(); };
  auto B = [&](const std::string& m, const std::vector<V>& p = {}) { return rpc.call(m, p).asBool(); };

  CHECK(throws(rpc, "gtty.transmit_text"));
  CHECK(throws(rpc, "gtty.transmit_text", {V::string("")}));
  CHECK(throws(rpc, "gtty.transmit_text", {V::integer(123)}));
  CHECK(throws(rpc, "gtty.transmit_text", {V::string(std::string("A\0B", 3))}));
  h.mode_ = ModemMode::Psk31;
  CHECK(throws(rpc, "gtty.transmit_text", {V::string("CQ")}));
  h.mode_ = ModemMode::Rtty;
  h.tx = true;
  CHECK(throws(rpc, "gtty.transmit_text", {V::string("CQ")}));
  h.tx = false;
  h.txText = "existing";
  CHECK(throws(rpc, "gtty.transmit_text", {V::string("CQ")}));
  CHECK_EQ(h.txText, std::string("existing"));
  h.txText.clear();
  rpc.call("gtty.transmit_text", {V::string("CQ ^r <TX>")});
  CHECK_EQ(h.txText, std::string("CQ ^r <TX>"));
  CHECK(h.tx);
  h.tx = false;
  h.txText.clear();

  // No devices, PTT or RF: the owner loop and deadlines use a virtual clock.
  {
    FakeHost live;
    auto now = FldigiRpc::Clock::time_point{};
    FldigiRpc r(live, [&] { return now; });
    const std::vector<V> text{V::string("CQ ^r <TX>")};
    for (const auto& method : {"gtty.live_start", "gtty.live_append"}) {
      CHECK(throws(r, method));
      CHECK(throws(r, method, {V::string("")}));
      CHECK(throws(r, method, {V::integer(1)}));
      CHECK(throws(r, method, {V::string("A"), V::string("B")}));
      CHECK(throws(r, method, {V::string(std::string("A\0B", 3))}));
    }
    CHECK(throws(r, "gtty.live_append", text));
    CHECK(throws(r, "gtty.live_end"));
    CHECK(throws(r, "gtty.live_end", {V::string("")}));
    live.mode_ = ModemMode::Psk31;
    CHECK(throws(r, "gtty.live_start", text));
    live.mode_ = ModemMode::Rtty;
    live.txText = "unsent";
    CHECK(throws(r, "gtty.live_start", text));
    CHECK_EQ(live.txText, std::string("unsent"));
    live.txText.clear();
    live.tx = true;
    CHECK(throws(r, "gtty.live_start", text));
    live.tx = false;
    live.inhibit = "CAT is owned by logger";
    try { r.call("gtty.live_start", text); CHECK(false); }
    catch (const std::runtime_error& e) { CHECK_EQ(std::string(e.what()), live.inhibit); }
    CHECK_EQ(live.starts, 0);
    live.inhibit.clear();
    CHECK(r.call("gtty.live_start", text).type == V::Type::Nil);
    CHECK(live.tx && live.hold);
    CHECK_EQ(live.txText, text[0].s);
    CHECK(throws(r, "gtty.live_start", text));
    CHECK(throws(r, "gtty.transmit_text", text));
    for (const auto& method : {"main.tx", "main.run_macro", "text.add_tx", "text.add_tx_bytes", "text.clear_tx"})
      CHECK(throws(r, method, text));
    live.txText.clear();  // modem has consumed everything; TX must remain held
    r.pollLive();
    CHECK(live.tx && live.hold);
    now += std::chrono::seconds(9);
    CHECK(r.call("gtty.live_append", {V::string(" A")}).type == V::Type::Nil);
    CHECK_EQ(live.txText, std::string(" A"));
    CHECK_EQ(live.starts, 1);  // append never restarts TX
    CHECK(throws(r, "gtty.live_append", {V::string("")}));
    CHECK(throws(r, "gtty.live_end", text));
    CHECK(r.call("gtty.live_end", {}).type == V::Type::Nil);
    CHECK(live.tx && live.stopping && live.hold);
    CHECK_EQ(live.ends, 1);
    CHECK_EQ(live.txText, std::string(" A"));  // no truncation while draining
    CHECK(throws(r, "gtty.live_append", text));
    CHECK(throws(r, "gtty.live_end"));
    CHECK(throws(r, "gtty.transmit_text", text));
    now += std::chrono::seconds(11);
    r.pollLive();  // idle limit does not interrupt a requested drain
    CHECK(live.tx);
    live.tx = false; live.stopping = false; live.txText.clear();
    r.pollLive();
    CHECK(!live.hold);

    r.call("gtty.live_start", text);
    r.call("main.abort", {});
    CHECK(!live.tx && !live.hold && live.txText.empty());
    CHECK(throws(r, "gtty.live_append", text));
    r.call("gtty.transmit_text", text);
    CHECK(throws(r, "gtty.live_start", text));
    r.call("main.abort", {});

    r.call("gtty.live_start", text);
    live.txText.clear();
    r.pollLive();  // start inactivity only once the modem queue is empty
    now += std::chrono::seconds(9);
    r.call("main.get_trx_state", {});
    CHECK(throws(r, "gtty.live_append", {V::string("")}));
    now += std::chrono::seconds(1);  // queries/rejected append do not renew inactivity
    r.pollLive();
    CHECK(!live.tx && !live.hold);
    CHECK(throws(r, "gtty.live_append", text));
    const int aborts = live.aborted;
    r.pollLive();
    CHECK_EQ(live.aborted, aborts);

    r.call("gtty.live_start", text);
    for (int i = 0; i < 13; ++i) {
      now += std::chrono::seconds(9);
      r.call("gtty.live_append", {V::string("A")});
    }
    now += std::chrono::seconds(3);
    CHECK(throws(r, "gtty.live_append", text));  // hard cap, not extended by appends
    CHECK(!live.tx && !live.hold);
    r.call("gtty.live_start", text);
    r.call("gtty.live_end", {});
    now += FldigiRpc::liveTxLimit;
    r.pollLive();
    CHECK(!live.tx && !live.hold);  // cap also bounds a stalled drain

    r.call("gtty.live_start", text);
    live.tx = false; live.txText.clear();
    r.pollLive();
    CHECK(!live.hold);
    CHECK(throws(r, "gtty.live_append", text));
    r.call("gtty.live_start", text);
    live.stopping = true;
    CHECK(throws(r, "gtty.live_append", text));
    CHECK(!live.hold);
    r.call("main.abort", {});

    r.call("gtty.live_start", text);
    live.mode_ = ModemMode::Psk31;
    CHECK(throws(r, "gtty.live_append", text));
    CHECK(!live.tx && !live.hold);
    live.mode_ = ModemMode::Rtty;
    r.call("gtty.live_start", text);
    live.inhibit = "unsafe settings changed";
    r.pollLive();
    CHECK(!live.tx && !live.hold);
    live.inhibit.clear();
    r.call("gtty.live_start", text);
    r.call("main.rx", {});
    CHECK(throws(r, "gtty.live_append", text));
    CHECK(!live.hold);
    r.call("text.clear_tx", {});

    for (const bool exception : {false, true}) {
      live.failStart = !exception;
      live.throwStart = exception;
      for (const auto& method : {"gtty.live_start", "gtty.transmit_text"}) {
        const int starts = live.starts;
        CHECK(throws(r, method, text));
        CHECK_EQ(live.starts, starts + 1);
        CHECK(!live.tx && !live.hold && live.txText.empty());
        CHECK(throws(r, "gtty.live_append", text));
      }
    }
    CHECK_EQ(live.dialChanges, 0);
    CHECK_EQ(live.modeChanges, 0);
  }

  // Pasted text is already handed to the modem: the unsent pane is empty,
  // but actual queued/in-flight characters must suppress the idle timer.
  {
    FakeHost queued;
    auto now = FldigiRpc::Clock::time_point{};
    FldigiRpc r(queued, [&] { return now; });
    r.call("gtty.live_start", {V::string(std::string(600, 'A'))});
    queued.pendingChars = 600;
    queued.txText.clear();
    r.pollLive();
    now += std::chrono::seconds(30);
    queued.pendingChars = 300;
    r.pollLive();
    CHECK(queued.tx && queued.hold);
    CHECK_EQ(queued.aborted, 0);
    queued.pendingChars = 0;
    r.pollLive();  // empty is observed now, not at the previous append/start
    now += std::chrono::seconds(9);
    r.pollLive();
    CHECK(queued.tx);
    r.call("gtty.live_append", {V::string("B")});
    now += std::chrono::seconds(15);
    r.pollLive();
    CHECK(queued.tx);
    queued.txText.clear();
    r.pollLive();  // a fresh empty interval after the second queue drains
    now += std::chrono::seconds(9);
    r.pollLive();
    CHECK(queued.tx && queued.hold);
    now += std::chrono::seconds(1);
    r.pollLive();
    CHECK(!queued.tx && !queued.hold);
    CHECK_EQ(queued.starts, 1);
    CHECK_EQ(queued.aborted, 1);
  }

  // The hard deadline is unconditional, including nonempty queues and drains.
  for (const bool draining : {false, true}) {
    FakeHost queued;
    auto now = FldigiRpc::Clock::time_point{};
    FldigiRpc r(queued, [&] { return now; });
    r.call("gtty.live_start", {V::string(std::string(600, 'A'))});
    queued.pendingChars = 600;
    queued.txText.clear();
    if (draining) r.call("gtty.live_end", {});
    now += std::chrono::seconds(30);
    queued.pendingChars = 300;
    r.pollLive();
    CHECK(queued.tx && queued.hold);
    CHECK_EQ(queued.pendingChars, size_t(300));
    now += std::chrono::seconds(89);
    queued.pendingChars = 1;  // includes a final character still being sent
    r.pollLive();
    CHECK(queued.tx && queued.hold);
    CHECK_EQ(queued.aborted, 0);
    now += std::chrono::seconds(1);
    r.pollLive();
    CHECK(!queued.tx && !queued.hold);
    CHECK_EQ(queued.pendingChars, size_t(0));
    CHECK_EQ(queued.aborted, 1);
    CHECK(throws(r, "gtty.live_append", {V::string("STALE")}));
  }

  // Actual policy used by RpcHost, not just a simulated refusal.
  {
    TxConfig tx;
    CHECK(!loggerTxInhibitReason(tx, false, true, false, false).empty());  // default CAT PTT
    CHECK(loggerTxInhibitReason(tx, true, true, false, false).empty());   // dedicated serial PTT
    for (const auto& cat : {std::pair<bool, bool>{true, false}, {false, true}, {true, true}}) {
      CHECK(!loggerTxInhibitReason(tx, true, true, cat.first, cat.second).empty());
    }
    tx.txMode = "RTTY";
    CHECK(!loggerTxInhibitReason(tx, true, true, false, false).empty());
    tx.txMode.clear();
    tx.method = TxConfig::Method::CatText;
    CHECK(!loggerTxInhibitReason(tx, true, true, false, false).empty());
    tx.method = TxConfig::Method::Afsk;
    CHECK(!loggerTxInhibitReason(tx, true, false, false, false).empty());
    tx.pttViaRig = false;
    CHECK(!loggerTxInhibitReason(tx, false, true, false, false).empty());  // no external/VOX PTT
    tx.method = TxConfig::Method::TinyFsk;
    tx.tinyfskPtt = true;
    CHECK(loggerTxInhibitReason(tx, false, false, false, false).empty());
    tx.pttViaRig = true;
    CHECK(loggerTxInhibitReason(tx, false, false, false, false).empty());
    CHECK(!loggerTxInhibitReason(tx, false, false, true, false).empty());
    CHECK(!loggerTxInhibitReason(tx, false, false, false, true).empty());
    tx.txMode = "RTTY";
    CHECK(!loggerTxInhibitReason(tx, false, false, false, false).empty()); // mode even with TinyFSK PTT
  }

  // CAT ownership is independent of the modem's keying/PTT configuration.
  {
    FakeHost cat;
    FldigiRpc r(cat);
    const std::vector<V> text{V::string("CQ")};
    for (const auto& state : {std::pair<bool, bool>{true, false}, {false, true}, {true, true}}) {
      cat.catEnabled = state.first;
      cat.catOpen = state.second;
      try { r.call("gtty.live_start", text); CHECK(false); }
      catch (const std::runtime_error& e) {
        CHECK(std::string(e.what()).find("only CAT owner") != std::string::npos);
      }
      CHECK_EQ(cat.starts, 0);
      CHECK(!cat.tx && !cat.hold && cat.txText.empty());
    }
    // gtty.transmit_text is as it was released: it goes out with gtty holding the rig.
    CHECK(r.call("gtty.transmit_text", text).type == V::Type::Nil);
    CHECK(cat.tx && !cat.hold);
    CHECK_EQ(cat.txText, std::string("CQ"));
    r.call("main.abort", {});
    cat.starts = 0;
    cat.catEnabled = cat.catOpen = false;
    r.call("gtty.live_start", text);
    cat.catEnabled = true;  // enabled after start, even if open failed
    CHECK(throws(r, "gtty.live_append", text));
    CHECK(!cat.tx && !cat.hold && cat.txText.empty());
    CHECK_EQ(cat.starts, 1);
    cat.catEnabled = false;
    r.call("gtty.live_start", text);
    cat.catOpen = true;  // stale open backend after settings disabled CAT
    r.pollLive();
    CHECK(!cat.tx && !cat.hold);
    CHECK_EQ(cat.starts, 2);
    CHECK_EQ(cat.dialChanges, 0);
    CHECK_EQ(cat.modeChanges, 0);
  }

  // A changed profile fences the old live session, even before the next timer
  // and even if some other operation has already put the new profile in TX.
  for (const bool draining : {false, true}) {
    FakeHost changed;
    FldigiRpc r(changed);
    const std::vector<V> text{V::string("OLD")};
    r.call("gtty.live_start", text);
    if (draining) r.call("gtty.live_end", {});
    changed.profile = "Contest";
    changed.txText = "NEW LOCAL TX";
    changed.tx = true;
    changed.stopping = false;
    CHECK(throws(r, "gtty.live_append", {V::string("STALE")}));
    CHECK(!changed.tx && !changed.hold && changed.txText.empty());
    CHECK_EQ(changed.starts, 1);
    CHECK_EQ(changed.aborted, 1);
    CHECK(throws(r, "gtty.live_end"));
    r.call("gtty.live_start", {V::string("NEW")});
    CHECK(changed.tx && changed.hold);
    CHECK_EQ(changed.txText, std::string("NEW"));
    CHECK_EQ(changed.starts, 2);
    r.call("main.abort", {});
  }

  // Double-click event stream: independent readers, repetition, restart and overflow.
  {
    CHECK_EQ(classifyContestClick("", "SP6ABC"), std::string("call"));
    CHECK_EQ(classifyContestClick("SP6ABC 599 ", "001"), std::string("exchange"));
    CHECK_EQ(classifyContestClick("SP6ABC 5NN 001 ", "AB12"), std::string("exchange"));
    for (const std::string stop : {"DE", "TU", "CQ", "QRZ", "K", "SK", "QSL"}) {
      // Clicked, DE and SK are Delaware and Saskatchewan; the others are never an exchange.
      const std::string clicked = stop == "DE" || stop == "SK" ? "exchange" : "";
      CHECK_EQ(classifyContestClick("SP6ABC 599 123 123 ", stop), clicked);
      CHECK_EQ(classifyContestClick("SP6ABC 5NN ", stop), clicked);
      CHECK_EQ(classifyContestClick("SP6ABC 599 123 " + stop + " ", "123"), std::string(""));
    }
    // DE and SK before the word end the exchange: what follows them is a callsign again.
    CHECK_EQ(classifyContestClick("SP6ABC 599 001 DE ", "SP9ABC"), std::string("call"));
    CHECK_EQ(classifyContestClick("SP6ABC 599 001 SK ", "SP9ABC"), std::string("call"));
    CHECK_EQ(classifyContestClick("W1AW 599 ", "DE"), std::string("exchange"));
    CHECK_EQ(classifyContestClick("VE5XX 599 ", "sk"), std::string("exchange"));
    CHECK_EQ(classifyContestClick("SP6ABC 599 123 ", "k"), std::string(""));
    CHECK_EQ(classifyContestClick("SP6ABC 599 123 123 ", "AB12"), std::string("exchange"));
    CHECK_EQ(classifyContestClick("SP6ABC 599 123 123 123 ", "AB12"), std::string(""));
    CHECK_EQ(contestClickAt("SP6ABC ", "599K", 3).kind, std::string(""));
    CHECK_EQ(classifyContestClick("SP6ABC ", "599"), std::string(""));
    CHECK_EQ(classifyContestClick("SP6ABC 599 001 TU ", "SP9ABC"), std::string("call"));
    CHECK_EQ(contestClickAt("SP6ABC ", "599123", 1).kind, std::string(""));
    CHECK_EQ(contestClickAt("SP6ABC ", "599123", 4).kind, std::string("exchange"));
    CHECK_EQ(contestClickAt("SP6ABC ", "599123", 4).word, std::string("123"));
    CHECK_EQ(contestClickAt("SP6ABC ", "5NNAB12", 4).word, std::string("AB12"));
    const std::string initial = S("gtty.get_contest_clicks", {V::string("")});
    const auto first = initial.find('|'), second = initial.find('|', first + 1);
    const std::string cursor = initial.substr(first + 1, second - first - 1) + ":0";
    h.clicks.append("call", "SP6ABC");
    h.clicks.append("call", "SP6ABC");
    h.clicks.append("exchange", "001");
    const std::string events = S("gtty.get_contest_clicks", {V::string(cursor)});
    CHECK(events.find("|3|ok\n1|call|SP6ABC\n2|call|SP6ABC\n3|exchange|001") != std::string::npos);
    CHECK_EQ(S("gtty.get_contest_clicks", {V::string(cursor)}), events);
    CHECK(S("gtty.get_contest_clicks", {V::string("old:0")}).find("|reset") != std::string::npos);
    for (int i = 0; i < 256; ++i) h.clicks.append("exchange", "1");
    CHECK(S("gtty.get_contest_clicks", {V::string(cursor)}).find("|overflow") != std::string::npos);
  }

  // ----------------------------------------------- the method list
  // Every method named is answered (an argument of the wrong type would be another error
  // than "unknown method"), and none is named twice.
  {
    const auto& names = FldigiRpc::methods();
    CHECK(names.size() > 100);
    CHECK_EQ(std::set<std::string>(names.begin(), names.end()).size(), names.size());
    V listed = rpc.call("system.listMethods", {});
    CHECK(listed.type == V::Type::Array);
    CHECK_EQ(listed.arr.size(), names.size());
    for (const auto& n : names) {
      FakeHost fresh;
      FldigiRpc r(fresh);
      std::string what;
      try { r.call(n, {V::string("RTTY"), V::integer(0)}); }
      catch (const std::exception& e) { what = e.what(); }
      if (what.find("unknown method") != std::string::npos) std::fprintf(stderr, "listed but not answered: %s\n", n.c_str());
      CHECK(what.find("unknown method") == std::string::npos);
    }
    CHECK_EQ(rpc.call("fldigi.list", {}).arr.size(), names.size());
    CHECK(throws(rpc, "modem.no_such_method"));
    CHECK_EQ(S("fldigi.name"), std::string("gtty"));
    CHECK(S("fldigi.name_version").rfind("gtty ", 0) == 0);
    CHECK(rpc.call("fldigi.version_struct", {}).type == V::Type::Struct);
  }

  // ----------------------------------------------- the modem
  CHECK_EQ(S("modem.get_name"), std::string("RTTY"));
  CHECK_EQ(S("modem.get_mode"), std::string("RTTY"));
  CHECK_EQ(S("modem.get_submode"), std::string(""));
  CHECK_EQ(I("modem.get_bandwidth"), 170);
  CHECK_EQ(I("modem.get_afc_search_range"), 60);
  CHECK_EQ(rpc.call("modem.get_names", {}).arr.size(), kModemCount);
  // set_by_name answers with the name it had, and refuses one gtty has no modem for.
  CHECK_EQ(S("modem.set_by_name", {V::string("BPSK31")}), std::string("RTTY"));
  CHECK(h.mode_ == ModemMode::Psk31);
  CHECK_EQ(S("modem.get_name"), std::string("BPSK31"));
  CHECK_EQ(S("modem.get_mode"), std::string("PSK"));
  CHECK_EQ(S("modem.get_submode"), std::string("PSK31"));
  CHECK_EQ(I("modem.get_id"), static_cast<int64_t>(modemInfo(ModemMode::Psk31).fldigiId));
  CHECK_EQ(I("modem.get_bandwidth"), 31);
  CHECK(throws(rpc, "modem.set_by_name", {V::string("THOR-16")}));
  CHECK(h.mode_ == ModemMode::Psk31);
  CHECK_EQ(S("modem.set_by_name", {V::string("OLIVIA-8/250")}), std::string("BPSK31"));
  CHECK_EQ(I("modem.get_bandwidth"), 250);
  // The carrier is read where AFC has it, and moved from where it was set.
  h.carrier = 1500; h.afcOffset = 7;
  CHECK_EQ(I("modem.get_carrier"), 1507);
  CHECK_EQ(I("modem.set_carrier", {V::integer(1000)}), 1000);
  CHECK_EQ(I("modem.inc_carrier", {V::integer(-50)}), 950);
  CHECK_EQ(h.carrier, 950.0);

  // ----------------------------------------------- frequency, transmit, switches
  CHECK_EQ(D("main.get_frequency"), 14080000.0);
  CHECK_EQ(D("main.set_frequency", {V::number(7040000)}), 14080000.0);   // the old one
  CHECK_EQ(D("rig.get_frequency"), 7040000.0);
  CHECK_EQ(D("main.inc_frequency", {V::number(500)}), 7040500.0);        // the new one
  CHECK_EQ(D("rig.set_frequency", {V::number(14080000)}), 7040500.0);
  CHECK_EQ(S("main.get_trx_status"), std::string("rx"));
  rpc.call("main.tx", {});
  CHECK(h.tx);
  CHECK_EQ(S("main.get_trx_status"), std::string("tx"));
  CHECK_EQ(S("main.get_trx_state"), std::string("TX"));
  rpc.call("main.rx", {});
  CHECK(!h.tx);
  rpc.call("main.tx", {});
  rpc.call("main.abort", {});
  CHECK(!h.tx);
  CHECK_EQ(h.aborted, 1);
  rpc.call("main.tune", {});   // accepted, and does not key
  CHECK(!h.tx);

  CHECK(B("main.get_afc"));
  CHECK(B("main.set_afc", {V::boolean(false)}));     // was on
  CHECK(!h.afcOn);
  CHECK(!B("main.toggle_afc"));                      // was off
  CHECK(h.afcOn);
  CHECK(!B("main.get_squelch"));
  CHECK(!B("main.set_squelch", {V::boolean(true)}));
  CHECK_EQ(h.squelchLevel, 0.5);                     // switched on from off: the middle
  CHECK_EQ(D("main.set_squelch_level", {V::number(30)}), 50.0);
  CHECK_EQ(D("main.get_squelch_level"), 30.0);
  CHECK(B("main.set_squelch", {V::boolean(true)}));  // already on: the level stays
  CHECK_EQ(D("main.get_squelch_level"), 30.0);
  rpc.call("main.set_squelch_level", {V::number(250)});
  CHECK_EQ(h.squelchLevel, 1.0);                     // clamped
  CHECK(B("main.toggle_squelch"));
  CHECK_EQ(h.squelchLevel, 0.0);
  CHECK(!B("main.set_reverse", {V::boolean(true)}));
  CHECK(h.rev);
  CHECK(B("main.toggle_reverse"));
  CHECK(!h.rev);
  CHECK_EQ(S("main.get_sideband"), std::string("LSB"));
  h.usb = true;
  CHECK_EQ(S("main.get_sideband"), std::string("USB"));
  rpc.call("main.run_macro", {V::integer(3)});
  CHECK_EQ(h.macro, 3);
  CHECK_EQ(I("main.get_max_macro_id"), 11);

  // ----------------------------------------------- text
  CHECK_EQ(I("text.get_rx_length"), 15);
  {
    V v = rpc.call("text.get_rx", {V::integer(3), V::integer(2)});
    CHECK(v.type == V::Type::Base64);
    CHECK_EQ(v.s, std::string("CQ"));
    // Out of range: what there is, never past the end.
    CHECK_EQ(rpc.call("text.get_rx", {V::integer(9), V::integer(100)}).s, std::string("W1AW K"));
    CHECK_EQ(rpc.call("text.get_rx", {V::integer(-5), V::integer(2)}).s, std::string("CQ"));
    CHECK_EQ(rpc.call("text.get_rx", {V::integer(100), V::integer(5)}).s, std::string(""));
    CHECK_EQ(rpc.call("text.get_rx", {V::integer(13), V::integer(-1)}).s, std::string(" K"));
  }
  rpc.call("text.add_tx", {V::string("W1AW DE N0CALL ")});
  rpc.call("text.add_tx_bytes", {V::string("K^r")});
  CHECK_EQ(h.txText, std::string("W1AW DE N0CALL K^r"));
  rpc.call("text.clear_tx", {});
  CHECK(h.txText.empty());
  rpc.call("text.clear_rx", {});
  CHECK_EQ(I("text.get_rx_length"), 0);

  // ----------------------------------------------- the log row
  rpc.call("log.set_call", {V::string("w1aw/p")});
  CHECK_EQ(S("log.get_call"), std::string("W1AW/P"));
  rpc.call("log.set_name", {V::string("Hiram")});
  rpc.call("log.set_rst_in", {V::string("579")});
  rpc.call("log.set_rst_out", {V::string("589")});
  rpc.call("log.set_exchange", {V::string("CT")});
  rpc.call("log.set_locator", {V::string("FN31pr")});
  rpc.call("log.set_qth", {V::string("Newington")});
  CHECK_EQ(S("log.get_name"), std::string("Hiram"));
  CHECK_EQ(S("log.get_rst_in"), std::string("579"));
  CHECK_EQ(S("log.get_rst_out"), std::string("589"));
  CHECK_EQ(S("log.get_exchange"), std::string("CT"));
  CHECK_EQ(S("log.get_locator"), std::string("FN31pr"));
  CHECK_EQ(S("log.get_qth"), std::string("Newington"));
  CHECK_EQ(S("log.get_serial_number"), std::string("001"));
  rpc.call("log.set_serial_number", {V::integer(42)});
  CHECK_EQ(S("log.get_serial_number_sent"), std::string("042"));
  CHECK_EQ(S("log.get_frequency"), std::string("14077.875"));   // the station's, in kHz
  CHECK_EQ(S("log.get_band"), std::string("20m"));
  CHECK_EQ(S("log.get_date_on").size(), size_t{8});
  CHECK_EQ(S("log.get_time_off").size(), size_t{4});
  rpc.call("log.clear", {});
  CHECK_EQ(h.logCleared, 1);
  CHECK_EQ(S("log.get_call"), std::string(""));

  // ----------------------------------------------- the rig
  CHECK_EQ(S("rig.get_name"), std::string("none"));
  h.haveRig = true;
  CHECK_EQ(S("rig.get_name"), std::string("Yaesu FT-710"));
  CHECK_EQ(S("rig.get_bandwidth"), std::string("500"));
  rpc.call("rig.set_name", {V::string("FT-710 (flrig)")});      // a logger's name for it stands
  CHECK_EQ(S("rig.get_name"), std::string("FT-710 (flrig)"));
  rpc.call("rig.set_mode", {V::string("PKTUSB")});
  CHECK_EQ(S("rig.get_mode"), std::string("PKTUSB"));
  CHECK_EQ(rpc.call("rig.get_modes", {}).arr.size(), size_t{6});
  CHECK_EQ(I("rig.get_notch"), 0);
  rpc.call("rig.set_notch", {V::integer(1800)});
  CHECK_EQ(I("rig.get_notch"), 1800);
  rpc.call("rig.set_notch", {V::integer(0)});
  CHECK_EQ(h.notch, 0.0);
  // Arguments left out read as nothing, not as a crash.
  rpc.call("log.set_call", {});
  CHECK_EQ(S("log.get_call"), std::string(""));

  TEST_MAIN_END();
}
