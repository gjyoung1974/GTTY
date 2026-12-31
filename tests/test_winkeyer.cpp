// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The WinKeyer keyer and the transmitter's CW through it, against a WinKeyer written from
// K1EL's manual on a pseudo-terminal (winkeyer_sim.h): what the keyer was told and what it
// keyed. No keyer, no rig and no radio.
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/rig/winkeyer.h"
#include "core/transmitter.h"
#include "check.h"
#include "winkeyer_sim.h"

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

struct Bench {
  WinKeyerSim sim;
  WinKeyer keyer;
  std::mutex mu;
  std::string echo;

  explicit Bench(WinKeyerSim::Options o = {}) : sim(o) {
    CHECK(sim.open());
    keyer.onCharsSent = [this](const std::string& s) { std::lock_guard<std::mutex> lk(mu); echo += s; };
    std::string err;
    CHECK(keyer.open(sim.device(), err));
    CHECK(waitFor([this] { return keyer.ready(); }, 6000));
  }
  std::string echoed() { std::lock_guard<std::mutex> lk(mu); return echo; }
  bool done(int ms) { return waitFor([this] { return keyer.pending() == 0 && !keyer.busy(); }, ms); }
};

}  // namespace

int main() {
  CHECK_EQ(winKeyerText("cq de n0call\r\n<ar> ~{x}|"), std::string("CQ DE N0CALL <AR> X"));

  // ----------------------------------------------- open, text, its echo, close
  {
    Bench b;
    CHECK(!b.keyer.failed());
    CHECK_EQ(b.keyer.version(), 31);
    b.keyer.setSpeed(25);
    const std::string text = "CQ CQ DE N0CALL N0CALL K";
    CHECK(b.keyer.sendText(text));
    CHECK(b.keyer.busy());               // at once: a stop just after must wait for it
    CHECK(b.done(5000));
    auto s = b.sim.seen();
    CHECK(s.hostOpen);
    CHECK_EQ(s.opens, 1);
    CHECK_EQ(s.mode, 0x04);              // the serial echo
    CHECK_EQ(s.wpm, 25);
    CHECK_EQ(s.sent, text);
    CHECK_EQ(b.echoed(), text);
    CHECK_EQ(s.unknown, 0);
    b.keyer.close();
    CHECK(waitFor([&] { return b.sim.seen().closes == 1; }, 1000));
    CHECK(!b.sim.seen().hostOpen);
  }

  // ----------------------------------------------- more than the keyer's buffer holds
  {
    Bench b;
    b.keyer.setSpeed(40);
    std::string text;
    for (int i = 0; text.size() < 400; ++i) text += "TEST " + std::to_string(i % 10) + " ";
    CHECK(b.keyer.sendText(text));
    CHECK(b.done(30000));
    auto s = b.sim.seen();
    CHECK_EQ(s.sent, text);
    CHECK_EQ(b.echoed(), text);
    CHECK_EQ(s.overflows, 0);
    CHECK(s.maxFill <= 40);              // a few characters ahead, no more
  }

  // ----------------------------------------------- clear drops what has not gone out
  {
    Bench b;
    b.keyer.setSpeed(20);
    std::string text(200, 'M');
    CHECK(b.keyer.sendText(text));
    CHECK(waitFor([&] { return b.sim.seen().sent.size() >= 5; }, 5000));
    b.keyer.clear();
    CHECK(b.done(1000));
    sleepMs(200);
    auto s = b.sim.seen();
    CHECK(s.clears >= 1);
    CHECK(s.sent.size() < 60);
    CHECK_EQ(b.keyer.pending(), size_t{0});
    // And the keyer sends what comes next.
    CHECK(b.keyer.sendText("K"));
    CHECK(b.done(3000));
    CHECK(b.sim.seen().sent.back() == 'K');
  }

  // ----------------------------------------------- Tune holds the key down
  {
    Bench b;
    b.keyer.tune(true);
    CHECK(waitFor([&] { return b.sim.seen().keyDown; }, 1000));
    CHECK(b.keyer.busy());
    b.keyer.tune(false);
    CHECK(waitFor([&] { return !b.sim.seen().keyDown; }, 1000));
    CHECK(b.done(1000));
    CHECK_EQ(b.sim.seen().tuneOn, 1);
    CHECK_EQ(b.sim.seen().tuneOff, 1);
  }

  // ----------------------------------------------- the paddle breaks in
  {
    Bench b;
    b.keyer.setSpeed(20);
    CHECK(b.keyer.sendText(std::string(100, 'O')));
    CHECK(waitFor([&] { return b.sim.seen().sent.size() >= 3; }, 5000));
    b.sim.paddle();
    CHECK(b.done(1000));
    sleepMs(100);
    CHECK(b.sim.seen().sent.size() < 40);
    CHECK_EQ(b.keyer.pending(), size_t{0});
  }

  // ----------------------------------------------- a keyer that says nothing after it has opened
  {
    WinKeyerSim::Options o;
    o.silent = true;
    o.speedup = 1;
    Bench b(o);
    b.keyer.setSpeed(40);
    auto t0 = Clock::now();
    CHECK(b.keyer.sendText("E E"));
    CHECK(b.done(6000));                 // by the clock, and the grace on top of it
    CHECK(Clock::now() - t0 > std::chrono::milliseconds(1500));
    CHECK_EQ(b.echoed(), std::string("E E"));
    CHECK_EQ(b.sim.seen().sent, std::string("E E"));
  }

  // ----------------------------------------------- nothing answers, and the cable pulled
  {
    WinKeyerSim::Options o;
    o.answers = false;
    WinKeyerSim sim(o);
    CHECK(sim.open());
    WinKeyer k;
    std::string err;
    CHECK(k.open(sim.device(), err));
    CHECK(waitFor([&] { return k.ready(); }, 6000));
    CHECK(k.failed());
    CHECK(k.takeError().find("no keyer answered") != std::string::npos);
    CHECK_EQ(sim.seen().opens, 3);
    CHECK(!k.open("/dev/gtty-no-such-port", err));
    CHECK(!err.empty());
  }
  {
    Bench b;
    b.keyer.setSpeed(20);
    CHECK(b.keyer.sendText(std::string(50, 'S')));
    sleepMs(100);
    b.sim.unplug();
    CHECK(waitFor([&] { return b.keyer.failed(); }, 3000));
    CHECK(b.done(1000));
    CHECK(!b.keyer.takeError().empty());
  }

  // ----------------------------------------------- the transmitter in CW through it
  {
    WinKeyerSim sim;
    CHECK(sim.open());
    AudioEngine engine;
    EventQueue events;
    Transmitter tx(&engine, nullptr, &events);
    std::vector<bool> ptt;
    std::string echo, said;
    auto drain = [&] {
      Event e;
      while (events.pop(e)) {
        if (auto* t = std::get_if<TxEchoEvent>(&e)) echo += t->text;
        if (auto* k = std::get_if<PttEvent>(&e)) ptt.push_back(k->on);
        if (auto* m = std::get_if<MessageEvent>(&e)) said += m->text;
      }
    };
    auto run = [&](int ms) {
      for (auto until = Clock::now() + std::chrono::milliseconds(ms); tx.transmitting() && Clock::now() < until;) {
        tx.tick();
        sleepMs(5);
      }
      drain();
      return !tx.transmitting();
    };
    TxConfig tc;
    tc.cwMethod = TxConfig::CwMethod::WinKeyer;
    tc.cwKeyerDevice = sim.device();
    tc.cwWpm = 30;
    tc.pttLeadMs = 0;
    std::string err;
    CHECK(tx.configure(tc, RttyParams{}, err));
    tx.setMode(ModemMode::Cw);
    sleepMs(300);                          // the keyer opening

    tx.sendText("cq ");                    // typed before the transmission is started
    tx.startTx();
    CHECK(tx.transmitting());
    CHECK(engine.txSource() == nullptr);
    tx.sendText("de n0call k\n");
    tx.stopTx();
    CHECK(tx.transmitting());              // not over before the keyer has sent it
    CHECK(run(8000));
    CHECK_EQ(sim.seen().sent, std::string("CQ DE N0CALL K "));
    CHECK_EQ(echo, std::string("CQ DE N0CALL K "));
    CHECK_EQ(sim.seen().wpm, 30);
    CHECK(ptt == std::vector<bool>({true, false}));

    // Abort stops the keyer in the middle.
    tx.startTx();
    tx.sendText(std::string(150, 'M'));
    tx.tick();
    sleepMs(150);
    tx.abortTx();
    CHECK(!tx.transmitting());
    sleepMs(200);
    CHECK(sim.seen().sent.size() < 15 + 60);
    CHECK(sim.seen().clears >= 1);

    // Tune holds the key down, and lets go.
    CHECK(tx.startTune());
    CHECK(waitFor([&] { return sim.seen().keyDown; }, 1000));
    tx.stopTx();
    CHECK(!tx.transmitting());
    CHECK(waitFor([&] { return !sim.seen().keyDown; }, 1000));

    // The same settings again do not open the keyer again; another port does, and one that
    // is not there is said, without stopping the rest from being configured.
    CHECK(tx.configure(tc, RttyParams{}, err));
    CHECK_EQ(sim.seen().opens, 1);
    tc.cwKeyerDevice = "/dev/gtty-no-such-port";
    drain();
    said.clear();
    CHECK(tx.configure(tc, RttyParams{}, err));
    drain();
    CHECK(said.find("WinKeyer") != std::string::npos);
    CHECK(waitFor([&] { return sim.seen().closes == 1; }, 1000));
    tx.startTx();
    CHECK(!tx.transmitting());
  }

  TEST_MAIN_END();
}
