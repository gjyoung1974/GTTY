// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The TinyFSK keyer and the transmitter's TinyFSK method against the TinyFSK 1.1.0 sketch
// on a pseudo-terminal (tinyfsk_sim.h): what the adapter was told, what it keyed on its FSK
// pin and what a receiver on that pin printed, with its serial buffer, its timer, its
// pauses and its boot loader as the firmware has them. No adapter, no rig and no radio: the
// levels on its pins and a real USB serial chip are not covered here.
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/rig/tinyfsk_keyer.h"
#include "core/transmitter.h"
#include "check.h"
#include "tinyfsk_sim.h"

using namespace gtty;
using Clock = std::chrono::steady_clock;

namespace {

void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

template <typename F>
bool waitFor(F cond, int ms) {
  auto until = Clock::now() + std::chrono::milliseconds(ms);
  while (!cond()) {
    if (Clock::now() >= until) return false;
    sleepMs(2);
  }
  return true;
}

// A keyer on a simulated adapter, with what it reported as sent.
struct Rig {
  TinyFskSim sim;
  TinyFskKeyer keyer;
  std::mutex mu;
  std::string echo;

  explicit Rig(TinyFskSim::Options o = {}, double baud = 45.45, bool invert = false) : sim(o) {
    CHECK(sim.open());
    keyer.onCharSent = [this](char c) { std::lock_guard<std::mutex> lk(mu); echo.push_back(c); };
    std::string err;
    RttyParams p;
    p.baud = baud;
    CHECK(keyer.open(sim.device(), p, invert, err));
    CHECK(waitFor([this] { return keyer.ready(); }, 8000));
  }
  std::string echoed() { std::lock_guard<std::mutex> lk(mu); return echo; }
  void send(const std::string& text) { for (char c : tinyFskText(text)) CHECK(keyer.sendChar(c)); }
  bool done(int ms) { return waitFor([this] { return keyer.pending() == 0 && !keyer.busy(); }, ms); }
};

std::string longText(size_t n) {
  std::string s;
  for (size_t i = 0; s.size() < n; ++i) s += "RY" + std::to_string(i % 10) + (i % 7 == 6 ? " " : "");
  s.resize(n);
  return s;
}

void keyerTests() {
  // The text as the adapter can take it.
  CHECK_EQ(tinyFskText("cq de n0call\n"), std::string("CQ DE N0CALL\r\n"));
  CHECK_EQ(tinyFskText("TNX ] 73 ~1 [x] a\\b {c}"), std::string("TNX ) 73 ?1 (X) A/B (C)"));
  CHECK_EQ(tinyFskText("caf\xc3\xa9\t\x07\r!"), std::string("CAF!"));

  {
    TinyFskKeyer none;
    std::string err;
    CHECK(!none.open("/dev/gtty-no-such-port", RttyParams{}, false, err));
    CHECK(err.find("/dev/gtty-no-such-port") != std::string::npos);
    CHECK(!none.isOpen());
    none.start();
    CHECK(!none.active());
    none.close();
  }

  // An adapter that is in its boot loader when the port is opened: nothing is written to
  // it until it has started, and then the speed and polarity are set, once.
  {
    TinyFskSim::Options o;
    o.bootMs = 700;
    Rig r(o, 75, true);
    auto s = r.sim.seen();
    CHECK_EQ(s.lostInBoot, 0);
    CHECK_EQ(s.baud, 75.0);
    CHECK(!s.markHigh);
    CHECK_EQ(s.eepromWrites, 2);
    CHECK_EQ(s.keyed, 0);
    // The same settings again are not written to its EEPROM again, and the adapter is not
    // asked for them again (the window gives them before every transmission, and PTT
    // would wait for the answer); a change is.
    RttyParams p;
    p.baud = 75;
    int asked = r.sim.seen().commands;
    r.keyer.setParams(p, true);
    sleepMs(300);
    CHECK_EQ(r.sim.seen().eepromWrites, 2);
    CHECK_EQ(r.sim.seen().commands, asked);
    p.baud = 50;
    r.keyer.setParams(p, true);
    CHECK(waitFor([&] { return r.sim.seen().baud == 50.0; }, 3000));
    CHECK_EQ(r.sim.seen().eepromWrites, 3);
    CHECK(r.keyer.takeError().empty());
  }

  // Polarity: with mark as LOW, a radio that takes LOW as mark prints the text, and one
  // that takes HIGH as mark does not.
  for (bool radioMarkHigh : {false, true}) {
    TinyFskSim::Options o;
    o.radioMarkHigh = radioMarkHigh;
    Rig r(o, 50, true);
    const std::string text = "RY 599 K";
    r.keyer.start();
    r.send(text);
    r.keyer.stop();
    CHECK(r.done(15000));
    auto s = r.sim.seen();
    CHECK(!s.markHigh);
    CHECK_EQ(s.baud, 50.0);
    CHECK_EQ(s.text, text);
    CHECK((s.decoded == text) == !radioMarkHigh);
  }

  // A contest exchange, with the shifts the adapter adds: the keyer is not done until the
  // adapter has dropped PTT, and reports each character as the adapter starts it.
  {
    Rig r;
    CHECK_EQ(r.sim.seen().eepromWrites, 0);   // it had these settings already
    const std::string text = "K1ABC 599 123 123 K1ABC";
    r.send(text);
    sleepMs(100);
    CHECK_EQ(r.sim.seen().keyed, 0);          // queued before start(): nothing is keyed
    r.keyer.start();
    r.keyer.stop();
    CHECK(r.done(15000));
    auto s = r.sim.seen();
    CHECK(!s.ptt);
    CHECK_EQ(s.keyed, 1);
    CHECK_EQ(s.text, text);
    CHECK(s.codes > static_cast<int>(text.size()) + 6);   // shifts went out too
    CHECK_EQ(s.idles, 0);
    CHECK_EQ(r.echoed(), text);
    CHECK_EQ(s.overflows, 0);
    CHECK_EQ(s.aborts, 0);
    // On the FSK pin: every code framed, and the text printed by a receiver that unshifts
    // on space and by one that does not.
    CHECK_EQ(s.decoded, text);
    CHECK_EQ(s.decodedUsos, text);
    CHECK_EQ(s.rxCodes, s.codes);
    CHECK_EQ(s.framingErrors, 0);
    CHECK_EQ(s.cutShort, 0);
    CHECK(s.leadMs >= 150 && s.leadMs < 175);   // the firmware's PTT lead
    // The firmware's first start bit is short by up to half a bit (its timer does not
    // wait for PTT); a stop bit is never under one bit for it.
    CHECK(s.minStartBits > 0.5 && s.minStopBits >= 1.0);
  }

  // A message longer than the adapter's serial buffer and than its send buffer's counter,
  // every byte of it reaching the adapter the moment it is written.
  {
    TinyFskSim::Options o;
    o.wireBaud = 0;
    Rig r(o);
    const std::string text = longText(600);
    r.keyer.start();
    r.send(text);
    r.keyer.stop();
    CHECK(r.done(60000));
    auto s = r.sim.seen();
    CHECK(!s.ptt);
    CHECK_EQ(s.overflows, 0);
    CHECK(s.text == text);
    CHECK(s.decoded == text);
    CHECK(r.echoed() == text);
    CHECK_EQ(s.keyed, 1);
    CHECK_EQ(s.bufferWraps, 0);
    CHECK_EQ(s.framingErrors, 0);
  }

  // Characters that are commands to the adapter do not reach it as commands.
  {
    Rig r;
    r.keyer.start();
    r.send("TNX ] 73 ~1 [OK]");
    r.keyer.stop();
    CHECK(r.done(15000));
    auto s = r.sim.seen();
    CHECK_EQ(s.text, std::string("TNX ) 73 ?1 (OK)"));
    CHECK_EQ(s.decoded, s.text);
    CHECK(s.markHigh);
    CHECK_EQ(s.eepromWrites, 0);
    CHECK_EQ(s.keyed, 1);
  }

  // Tune: keyed with nothing to send until told to stop.
  {
    Rig r;
    r.keyer.start();
    CHECK(waitFor([&] { return r.sim.seen().idles > 5; }, 5000));
    CHECK(r.sim.seen().ptt);
    r.keyer.abort();
    CHECK(waitFor([&] { return !r.sim.seen().ptt; }, 2000));
    CHECK(r.done(2000));
  }

  // Abort, and the port closed straight after it: the adapter is told to drop its buffer.
  {
    Rig r;
    const std::string text = longText(200);
    r.keyer.start();
    r.send(text);
    CHECK(waitFor([&] { return r.echoed().size() >= 5; }, 5000));
    r.keyer.abort();
    r.keyer.close();
    CHECK(waitFor([&] { return !r.sim.seen().ptt; }, 1000));
    auto s = r.sim.seen();
    CHECK_EQ(s.aborts, 1);
    CHECK(s.text.size() < 60);
    sleepMs(300);
    CHECK_EQ(r.sim.seen().text.size(), s.text.size());
    CHECK(!r.sim.seen().ptt);
  }

  // The port closed in the middle of a transmission, with no abort asked for.
  {
    Rig r;
    r.keyer.start();
    r.send(longText(200));
    CHECK(waitFor([&] { return r.echoed().size() >= 5; }, 5000));
    r.keyer.close();
    CHECK(waitFor([&] { return !r.sim.seen().ptt; }, 1000));
    CHECK_EQ(r.sim.seen().aborts, 1);
    CHECK(r.sim.seen().text.size() < 60);
  }

  // An abort and a new transmission straight after it: the abort is not lost.
  {
    Rig r;
    r.keyer.start();
    r.send(longText(200));
    CHECK(waitFor([&] { return r.echoed().size() >= 5; }, 5000));
    r.keyer.abort();
    r.keyer.start();
    r.send("NEW");
    r.keyer.stop();
    CHECK(r.done(15000));
    auto s = r.sim.seen();
    CHECK_EQ(s.aborts, 1);
    CHECK_EQ(s.keyed, 2);
    CHECK(s.text.size() < 60);
    CHECK(s.text.size() >= 3 && s.text.substr(s.text.size() - 3) == "NEW");
    CHECK(!s.ptt);
  }

  // Cancel: what was queued is dropped, here and in the adapter, and the transmission goes on.
  {
    Rig r;
    r.keyer.start();
    r.send(longText(200));
    CHECK(waitFor([&] { return r.echoed().size() >= 5; }, 5000));
    r.keyer.cancel();
    r.send("END");
    r.keyer.stop();
    CHECK(r.done(15000));
    auto s = r.sim.seen();
    CHECK(s.text.size() < 60);
    CHECK(s.text.size() >= 3 && s.text.substr(s.text.size() - 3) == "END");
    CHECK(!s.ptt);
  }

  // Text that arrives after the stop still goes out before the keyer is done.
  {
    Rig r;
    r.keyer.start();
    r.send("ONE");
    r.keyer.stop();
    sleepMs(40);
    r.send(" TWO");
    r.keyer.stop();
    CHECK(r.done(15000));
    CHECK_EQ(r.sim.seen().text, std::string("ONE TWO"));
    CHECK_EQ(r.sim.seen().decoded, std::string("ONE TWO"));
    CHECK(!r.sim.seen().ptt);
  }

  // An adapter that prints nothing is driven by the clock, at its real speed.
  {
    TinyFskSim::Options o;
    o.speedup = 1;
    o.silent = true;
    Rig r(o, 75);
    CHECK_EQ(r.sim.seen().baud, 75.0);
    const std::string text = "RY 599 K";
    r.keyer.start();
    r.send(text);
    r.keyer.stop();
    CHECK(r.done(15000));
    CHECK(waitFor([&] { return !r.sim.seen().ptt; }, 400));
    auto s = r.sim.seen();
    CHECK_EQ(s.text, text);
    CHECK_EQ(s.decoded, text);
    CHECK_EQ(r.echoed(), text);
    CHECK_EQ(s.overflows, 0);
  }

  // The adapter unplugged: the keyer says so, and holds nothing back.
  {
    Rig r;
    r.sim.unplug();
    r.keyer.start();
    r.send("LOST");
    CHECK(waitFor([&] { return r.keyer.failed(); }, 3000));
    CHECK(!r.keyer.takeError().empty());
    CHECK(r.done(1000));
  }
}

// The transmitter as the window drives it: tick() every few milliseconds.
struct Bench {
  TinyFskSim sim;
  AudioEngine engine;
  EventQueue events;
  Transmitter tx{&engine, nullptr, &events};
  std::string echo;
  std::vector<bool> ptt;
  std::vector<std::string> messages;
  bool keyed = false;            // onPtt
  bool adapterKeyedAtRx = false; // the adapter still had PTT when the transmitter said RX

  explicit Bench(TxConfig tc = {}) {
    CHECK(sim.open());
    tc.method = TxConfig::Method::TinyFsk;
    tc.fskDevice = sim.device();
    std::string err;
    CHECK(tx.configure(tc, RttyParams{}, err));
    tx.onPtt = [this](bool on) {
      keyed = on;
      if (!on && sim.seen().ptt) adapterKeyedAtRx = true;
    };
  }
  void tick() {
    tx.tick();
    Event e;
    while (events.pop(e)) {
      if (auto* t = std::get_if<TxEchoEvent>(&e)) echo += t->text;
      if (auto* k = std::get_if<PttEvent>(&e)) ptt.push_back(k->on);
      if (auto* m = std::get_if<MessageEvent>(&e)) messages.push_back(m->text);
    }
  }
  // The adapter takes a moment to start: until then the transmitter refuses, with a message.
  bool start() {
    bool ok = waitFor([this] {
      tx.startTx();
      tick();
      return tx.transmitting();
    }, 8000);
    messages.clear();   // "still starting", each time it was refused
    return ok;
  }
  bool runOut(int ms) {
    bool ok = waitFor([this] { tick(); return !tx.transmitting(); }, ms);
    sleepMs(20);
    tick();
    return ok;
  }
};

void transmitterTests() {
  {
    Bench b;
    b.tx.startTx();   // straight away: the adapter is still in its boot loader
    b.tick();
    CHECK(!b.tx.transmitting());
    CHECK_EQ(b.messages.size(), size_t(1));
    CHECK(b.ptt.empty());
    b.messages.clear();

    CHECK(b.start());
    b.tx.sendText("cq de n0call [~]\n");
    CHECK(b.tx.pending() > 0);
    b.tx.stopTx();
    CHECK(b.runOut(20000));
    auto s = b.sim.seen();
    CHECK_EQ(s.text, std::string("CQ DE N0CALL (?)\r\n"));
    CHECK_EQ(s.decoded, s.text);
    CHECK_EQ(s.decodedUsos, s.text);
    CHECK_EQ(b.echo, s.text);
    CHECK(!s.ptt);
    CHECK(!b.adapterKeyedAtRx);
    CHECK(b.ptt == (std::vector<bool>{true, false}));
    CHECK_EQ(s.keyed, 1);
    CHECK(b.messages.empty());

    // The same adapter stays open through a change of settings: it is not reset.
    TxConfig tc = b.tx.config();
    std::string err;
    CHECK(b.tx.configure(tc, RttyParams{}, err));
    b.tx.startTx();
    b.tick();
    CHECK(b.tx.transmitting());

    // Dropping what is queued: little more goes out, and the transmission ends.
    b.echo.clear();
    b.tx.sendText(longText(300));
    CHECK(waitFor([&] { b.tick(); return b.echo.size() >= 5; }, 5000));
    b.tx.cancelPending();
    b.tx.stopTx();
    CHECK(b.runOut(5000));
    CHECK(b.sim.seen().text.size() < s.text.size() + 60);
    CHECK(!b.sim.seen().ptt);
    CHECK_EQ(b.tx.pending(), size_t(0));

    // Abort.
    CHECK(b.start());
    b.tx.sendText(longText(300));
    CHECK(waitFor([&] { b.tick(); return b.sim.seen().ptt; }, 3000));
    b.tx.abortTx();
    CHECK(!b.tx.transmitting());
    CHECK(waitFor([&] { return !b.sim.seen().ptt; }, 1000));

    // Tune keys the adapter until it is stopped.
    CHECK(waitFor([&] { return b.tx.startTune(); }, 3000));
    CHECK(waitFor([&] { return b.sim.seen().idles > 3; }, 5000));
    b.tx.stopTx();
    CHECK(!b.tx.transmitting());
    CHECK(waitFor([&] { return !b.sim.seen().ptt; }, 1000));
    CHECK(b.messages.empty());
  }

  // The adapter keys PTT: a CW ID at the end has nothing to key with, and is left out
  // instead of holding the transmission for its length.
  {
    TxConfig tc;
    tc.tinyfskPtt = true;
    tc.cwIdAtEnd = true;
    tc.cwIdText = "N0CALL N0CALL N0CALL";
    Bench b(tc);
    CHECK(b.start());
    b.tx.sendText("TEST");
    b.tx.stopTx();
    CHECK(b.runOut(20000));
    auto off = b.sim.seen().pttOffAt;
    CHECK(!b.tx.sendingCwId());
    CHECK(Clock::now() - off < std::chrono::milliseconds(500));
    CHECK_EQ(b.sim.seen().text, std::string("TEST"));
    CHECK(b.ptt == (std::vector<bool>{true, false}));
    b.tx.sendCwId();
    b.tick();
    CHECK(!b.tx.transmitting());
    CHECK_EQ(b.messages.size(), size_t(1));
  }

  // A port that cannot be opened: configure() says so and nothing is keyed after it.
  {
    AudioEngine engine;
    EventQueue events;
    Transmitter tx{&engine, nullptr, &events};
    TxConfig tc;
    tc.method = TxConfig::Method::TinyFsk;
    tc.fskDevice = "/dev/gtty-no-such-port";
    std::string err;
    CHECK(!tx.configure(tc, RttyParams{}, err));
    CHECK(err.find("/dev/gtty-no-such-port") != std::string::npos);
    bool keyed = false;
    tx.onPtt = [&](bool on) { keyed = keyed || on; };
    tx.startTx();
    tx.sendText("CQ");
    CHECK(!tx.transmitting());
    CHECK(!tx.startTune());
    CHECK(!keyed);
  }

  // The adapter unplugged during a transmission: it ends, with a message.
  {
    Bench b;
    CHECK(b.start());
    b.tx.sendText(longText(100));
    CHECK(waitFor([&] { b.tick(); return b.echo.size() >= 3; }, 5000));
    b.sim.unplug();
    CHECK(b.runOut(5000));
    CHECK(!b.messages.empty());
    CHECK(b.ptt == (std::vector<bool>{true, false}));
  }
}

}  // namespace

int main() {
  {
    TinyFskSim probe;
    if (!probe.open()) {
      std::printf("SKIP: no pseudo-terminal\n");
      TEST_MAIN_END();
    }
  }
  keyerTests();
  transmitterTests();
  TEST_MAIN_END();
}
