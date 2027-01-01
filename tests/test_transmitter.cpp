// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The transmitter in RTTY with audio keying (AFSK), driven as the sound card and the
// window's tick drive it: the text and its echo, a stop that lets the queue run out,
// abort, dropping what is queued, Tune and its time-out, the CW ID, and the PTT events
// around all of them; and CW, as a keyed tone and through a rig's keyer. No sound device and no rig: the audio is pulled here.
// (The audio modes are covered in test_olivia, PTT lines in test_ptt.)
// The last parts key Hamlib's dummy rig, made slow to answer as flrig can be.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/modem/cw_demod.h"
#include "core/transmitter.h"
#include "check.h"
#include "rtty_sim.h"

using namespace gtty;

namespace {

struct Bench {
  AudioEngine engine;
  EventQueue events;
  Transmitter tx{&engine, nullptr, &events};
  std::vector<float> out, buf = std::vector<float>(480);
  std::string echo;
  std::vector<bool> ptt;       // PttEvents in order
  std::vector<bool> keyed;     // onPtt calls in order

  explicit Bench(TxConfig tc = {}, RttyParams p = {}) {
    tc.pttLeadMs = 0;
    std::string err;
    CHECK(tx.configure(tc, p, err));
    tx.onPtt = [this](bool on) { keyed.push_back(on); };
  }
  // 10 ms of audio a buffer, then what the window does every 50 ms.
  void pull(int buffers) {
    for (int i = 0; i < buffers && engine.txSource(); ++i) {
      engine.txSource()->generate(buf.data(), buf.size());
      out.insert(out.end(), buf.begin(), buf.end());
    }
    tx.tick();
    Event e;
    while (events.pop(e)) {
      if (auto* t = std::get_if<TxEchoEvent>(&e)) echo += t->text;
      if (auto* k = std::get_if<PttEvent>(&e)) ptt.push_back(k->on);
    }
  }
  // Until the transmission has ended (the last of it is given 120 ms to reach the sound card).
  bool runOut(int limit = 3000) {
    for (int i = 0; i < limit && tx.transmitting(); ++i) {
      pull(10);
      if (tx.pending() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    pull(0);
    return !tx.transmitting();
  }
};

// The strongest frequency in `x`, by counting zero crossings.
double toneHz(const std::vector<float>& x, size_t from, size_t to, double fs) {
  int crossings = 0;
  for (size_t i = from + 1; i < to && i < x.size(); ++i)
    if ((x[i - 1] < 0) != (x[i] < 0)) ++crossings;
  return crossings * fs / (2.0 * static_cast<double>(to - from));
}

// Hamlib's dummy rig behind a backend that acts at once and answers later, as flrig does
// while it confirms the change with the rig. `calls` is what reached the rig, in order.
struct SlowRig : RigControl {
  int answerMs = 0;            // PTT on
  int offAnswerMs = 0;         // PTT off
  int modeAnswerMs = 0;        // a mode change
  std::atomic<int> answers{0};
  std::mutex mu;
  std::vector<std::string> calls;
  void note(const std::string& what) { std::lock_guard<std::mutex> lk(mu); calls.push_back(what); }
  std::vector<std::string> take() { std::lock_guard<std::mutex> lk(mu); auto c = calls; calls.clear(); return c; }
  bool setPtt(bool on, const std::function<void()>& issued = {}) override {
    bool ok = RigControl::setPtt(on, [&] { note(on ? "ptt on" : "ptt off"); if (issued) issued(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(on ? answerMs : offAnswerMs));
    ++answers;
    return ok;
  }
  bool setMode(const std::string& mode, int widthHz = -1) override {
    note("mode " + mode);
    bool ok = RigControl::setMode(mode, widthHz);
    std::this_thread::sleep_for(std::chrono::milliseconds(modeAnswerMs));
    return ok;
  }
};

float peakOf(const std::vector<float>& x) {
  float p = 0;
  for (float v : x) p = std::max(p, std::fabs(v));
  return p;
}

}  // namespace

int main() {
  const RttyParams p;

  // ----------------------------------------------- CW as a keyed audio tone
  {
    TxConfig tc;
    tc.cwMethod = TxConfig::CwMethod::Audio;
    tc.cwWpm = 25;
    tc.pskLevel = 0.5f;
    tc.cwIdText = "N0CALL";
    tc.cwIdAtEnd = true;                   // not in CW: the call is in the text
    Bench b(tc);
    b.tx.setMode(ModemMode::Cw);
    b.tx.setPskCarrier(700);
    b.tx.startTx();
    CHECK(b.tx.transmitting());
    b.tx.sendText("cq de n0call ~\nk");    // no code for the tilde; the line end is a word gap
    b.tx.stopTx();
    CHECK(b.runOut());
    CHECK(!b.tx.sendingCwId());
    CHECK_EQ(b.echo, std::string("CQ DE N0CALL  K"));
    CHECK(b.ptt == std::vector<bool>({true, false}));
    CHECK(peakOf(b.out) > 0.45f && peakOf(b.out) <= 0.5f);
    // As long as the code is at that speed, and no longer than the ramp and the drain after it.
    const double want = morseSeconds("CQ DE N0CALL  K", 25);
    size_t last = 0;
    for (size_t k = 0; k < b.out.size(); ++k) if (std::fabs(b.out[k]) > 0.01f) last = k;
    const double got = static_cast<double>(last) / 48000.0;   // to the end of the K: without the gap after it
    CHECK(std::fabs(got - (want - 3 * 1.2 / 25)) < 0.05);
    // The decoder reads it back.
    CwDemod d;
    std::string heard;
    d.onChar = [&](char c) { heard.push_back(c); };
    std::vector<float> low(b.out.size() / 4 + 12000, 0.f);
    for (size_t k = 0; k + 3 < b.out.size(); k += 4) low[k / 4] = 0.25f * (b.out[k] + b.out[k + 1] + b.out[k + 2] + b.out[k + 3]);
    d.process(low.data(), low.size());
    d.finish();
    CHECK(heard.find("CQ DE N0CALL") != std::string::npos);

    // Tune is a steady tone at the pitch; the CW ID is not sent in CW.
    b.out.clear();
    CHECK(b.tx.startTune());
    b.pull(50);
    CHECK(std::fabs(toneHz(b.out, 4800, 24000, 48000) - 700.0) < 3.0);
    b.tx.stopTx();
    CHECK(!b.tx.transmitting());
    b.tx.sendCwId();
    CHECK(!b.tx.transmitting());
  }

  // ----------------------------------------------- CW through the rig's keyer
  {
    struct KeyerRig : SlowRig {
      bool takesSpeed = true;
      bool sendText(const std::string& t) override { note("text " + t); return true; }
      bool stopText() override { note("stop"); return true; }
      bool setKeySpeed(int wpm) override { note("wpm " + std::to_string(wpm)); return takesSpeed; }
      int keySpeed() override { return 40; }
    };
    auto drain = [](EventQueue& events, std::string& echo, std::string& said) {
      Event e;
      while (events.pop(e)) {
        if (auto* t = std::get_if<TxEchoEvent>(&e)) echo += t->text;
        if (auto* m = std::get_if<MessageEvent>(&e)) said += m->text;
      }
    };
    // Without a rig there is nothing to key, and what was typed is not kept.
    {
      Bench b;
      b.tx.setMode(ModemMode::Cw);
      b.tx.sendText("cq");
      b.tx.startTx();
      CHECK(!b.tx.transmitting());
      CHECK_EQ(b.tx.pending(), size_t{0});
      CHECK(!b.tx.startTune());
    }
    KeyerRig rig;
    RigConfig rc;
    rc.enabled = true;
    rc.model = 1;
    std::string err;
    CHECK(rig.open(rc, err));
    AudioEngine engine;
    EventQueue events;
    Transmitter tx(&engine, &rig, &events);
    TxConfig tc;
    tc.cwWpm = 30;
    tc.cwTxMode = "CW";
    tc.monitorLevel = 0.5f;                // RTTY's monitor: not in CW
    CHECK(tx.configure(tc, p, err));
    tx.setMode(ModemMode::Cw);
    const std::string before = "FM";       // the dummy rig's mode, which it is given back

    using clock = std::chrono::steady_clock;
    const std::string text = "cq cq de n0call n0call k\n";   // 25 characters: two commands
    auto t0 = clock::now();
    tx.startTx();
    CHECK(tx.transmitting());
    CHECK(engine.txSource() == nullptr);   // no audio
    tx.sendText(text);
    tx.stopTx();
    CHECK(tx.transmitting());
    std::string echo, said;
    for (int i = 0; i < 4000 && tx.transmitting(); ++i) {
      tx.tick();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(!tx.transmitting());
    const double took = std::chrono::duration<double>(clock::now() - t0).count();
    tx.waitForRig();
    drain(events, echo, said);
    CHECK_EQ(echo, std::string("CQ CQ DE N0CALL N0CALL K "));
    // PTT is held while the keyer sends, which gtty knows by the count alone.
    const double want = morseSeconds("CQ CQ DE N0CALL N0CALL K ", 30);
    CHECK(took > want && took < want + 1.0);
    std::vector<std::string> calls = rig.take();
    CHECK(calls == std::vector<std::string>({"mode CW", "wpm 30", "ptt on", "text CQ CQ DE N0CALL N0CALL K", "text  ", "ptt off", "mode " + before}));
    CHECK(!rig.state().ptt);

    // A rig that keeps its own speed is paced by it: 40 WPM here.
    rig.takesSpeed = false;
    t0 = clock::now();
    tx.startTx();
    tx.sendText("paris paris");
    tx.stopTx();
    for (int i = 0; i < 4000 && tx.transmitting(); ++i) {
      tx.tick();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const double took40 = std::chrono::duration<double>(clock::now() - t0).count();
    CHECK(took40 > morseSeconds("PARIS PARIS", 40) && took40 < morseSeconds("PARIS PARIS", 30));
    tx.waitForRig();
    rig.take();

    // Abort stops the keyer; Tune and the CW ID are not for it.
    tx.startTx();
    tx.sendText("test test test");
    tx.tick();
    tx.abortTx();
    CHECK(!tx.transmitting());
    tx.waitForRig();
    calls = rig.take();
    CHECK(std::find(calls.begin(), calls.end(), "stop") != calls.end());
    CHECK(calls.back() == "mode " + before);
    CHECK(!tx.startTune());
    CHECK(!tx.transmitting());

    // A keyer that plays one message at a time and keys the transmitter itself (Yaesu
    // FT-710): no PTT, which would be a carrier, but break-in, put back as it was; whole
    // words to a message, and the next when the last has been sent.
    struct MessageRig : KeyerRig {
      int breakInNow = 0;
      bool keyerPlaysMessages() const override { return true; }
      bool setBreakIn(bool on) override { note(on ? "break-in on" : "break-in off"); breakInNow = on; return true; }
      int breakIn() override { return breakInNow; }
    };
    MessageRig mrig;
    CHECK(mrig.open(rc, err));
    Transmitter mtx(&engine, &mrig, &events);
    tc.cwWpm = 60;
    CHECK(mtx.configure(tc, p, err));
    mtx.setMode(ModemMode::Cw);
    const std::string words = "cq cq cq de n0call n0call n0call cq cq cq de n0call n0call k";   // 60 characters
    auto run = [&] {
      mtx.startTx();
      mtx.sendText(words);
      mtx.stopTx();
      for (int i = 0; i < 6000 && mtx.transmitting(); ++i) {
        mtx.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      CHECK(!mtx.transmitting());
      mtx.waitForRig();
      return mrig.take();
    };
    calls = run();
    CHECK(calls == std::vector<std::string>({"mode CW", "break-in on", "wpm 60", "text CQ CQ CQ DE N0CALL N0CALL N0CALL CQ CQ CQ DE ", "text N0CALL N0CALL K", "break-in off", "mode " + before}));
    CHECK(!mrig.state().ptt);
    // Break-in that was on is left on.
    mrig.breakInNow = 1;
    calls = run();
    CHECK(std::find(calls.begin(), calls.end(), "break-in off") == calls.end());
    CHECK(std::find(calls.begin(), calls.end(), "ptt on") == calls.end());
    mrig.close();
    rig.close();
  }

  // ----------------------------------------------- text out, echo back, a graceful stop
  {
    TxConfig tc;
    tc.afskLevel = 0.5f;
    Bench b(tc);
    CHECK(!b.tx.transmitting());
    CHECK_EQ(b.tx.pending(), size_t{0});
    b.tx.sendText("cq de ");               // typed before the transmitter is on: queued
    CHECK(b.tx.pending() > 0);
    b.tx.startTx();
    CHECK(b.tx.transmitting());
    CHECK(b.engine.txSource() != nullptr);
    b.pull(100);
    b.tx.sendText("N0CALL 599 k");
    while (b.tx.pending() > 0) b.pull(10);
    b.pull(60);                            // the operator pauses: diddle, nothing echoed
    CHECK(b.tx.transmitting());
    CHECK(!b.tx.stopping());
    b.tx.stopTx();
    CHECK(b.tx.stopping());
    CHECK(b.runOut());
    CHECK(!b.tx.stopping());
    CHECK(b.engine.txSource() == nullptr);
    CHECK_EQ(b.echo, std::string("CQ DE N0CALL 599 K"));   // Baudot has one case
    CHECK(std::fabs(peakOf(b.out) - 0.5f) < 0.02f);        // at the level set, not above
    CHECK_EQ(trim(demodulate(b.out, 48000, p, true)), std::string("CQ DE N0CALL 599 K"));
    // PTT: on once, off once, and the callback before the event's turn.
    CHECK(b.ptt == std::vector<bool>({true, false}));
    CHECK(b.keyed == std::vector<bool>({true, false}));
    // stop and abort with the transmitter off do nothing.
    b.tx.stopTx();
    b.tx.abortTx();
    b.pull(1);
    CHECK_EQ(b.ptt.size(), size_t{2});
  }

  // ----------------------------------------------- a second start while stopping carries on
  {
    Bench b;
    b.tx.startTx();
    b.tx.sendText("ONE ");
    b.pull(20);
    b.tx.stopTx();
    CHECK(b.tx.stopping());
    b.tx.startTx();                        // the operator changed their mind
    CHECK(!b.tx.stopping());
    b.tx.sendText("TWO");
    while (b.tx.pending() > 0) b.pull(10);
    b.pull(100);
    CHECK(b.tx.transmitting());            // still on: the stop was taken back
    b.tx.stopTx();
    CHECK(b.runOut());
    CHECK_EQ(b.echo, std::string("ONE TWO"));
    CHECK(b.ptt == std::vector<bool>({true, false}));
  }

  // ----------------------------------------------- long lines are wrapped at a space
  {
    TxConfig tc;
    tc.wrapColumn = 10;
    Bench b(tc);
    b.tx.startTx();
    b.tx.sendText("THE QUICK BROWN ");     // typed in pieces: the column carries over
    b.tx.sendText("FOX JUMPS\nOVER THE LAZY DOG");
    while (b.tx.pending() > 0) b.pull(10);
    b.tx.stopTx();
    CHECK(b.runOut());
    CHECK_EQ(b.echo, std::string("THE QUICK BROWN\r\nFOX JUMPS\r\nOVER THE LAZY\r\nDOG"));
    // The next transmission starts a line of its own.
    b.echo.clear();
    b.tx.startTx();
    b.tx.sendText("ABCDEFGH IJ KL");
    while (b.tx.pending() > 0) b.pull(10);
    b.tx.stopTx();
    CHECK(b.runOut());
    CHECK_EQ(b.echo, std::string("ABCDEFGH IJ\r\nKL"));
  }

  // ----------------------------------------------- abort, and dropping what is queued
  {
    Bench b;
    b.tx.startTx();
    b.tx.sendText("THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG");
    b.pull(100);                           // a second in: some of it has gone out
    b.tx.abortTx();
    CHECK(!b.tx.transmitting());
    CHECK(b.engine.txSource() == nullptr);
    CHECK_EQ(b.tx.pending(), size_t{0});
    b.pull(0);
    CHECK(b.echo.size() > 2 && b.echo.size() < 12);
    CHECK(std::string("THE QUICK BROWN FOX").rfind(b.echo, 0) == 0);
    CHECK(b.ptt == std::vector<bool>({true, false}));

    // The next transmission has nothing of the last one in it.
    b.echo.clear();
    b.out.clear();
    b.tx.startTx();
    b.tx.sendText("ABC");
    while (b.tx.pending() > 2) b.pull(5);  // "A" is on its way
    b.tx.sendText(" LEFT UNSENT LEFT UNSENT");
    b.tx.cancelPending();                  // Esc once: what has not started is dropped ...
    b.tx.stopTx();                         // ... and the transmission ends in good order
    CHECK(b.runOut());
    CHECK(!b.echo.empty() && std::string("ABC").rfind(b.echo, 0) == 0);
    CHECK(b.echo.find("UNSENT") == std::string::npos);
    CHECK(trim(demodulate(b.out, 48000, p, true)).find("UNSENT") == std::string::npos);
  }

  // ----------------------------------------------- Tune
  {
    TxConfig tc;
    tc.afskLevel = 0.4f;
    tc.tuneTimeoutSec = 1;
    Bench b(tc);
    CHECK(b.tx.startTune());
    CHECK(b.tx.tuning());
    CHECK(b.tx.transmitting());
    CHECK(b.tx.startTune());               // again: still tuning
    b.pull(50);
    // A steady mark: one tone, no keying.
    CHECK(std::fabs(toneHz(b.out, 4800, 24000, 48000) - p.markFreq) < 3.0);
    CHECK(b.echo.empty());
    CHECK(trim(demodulate(b.out, 48000, p, true)).empty());
    b.tx.stopTx();                         // stops at once, there is no queue to finish
    CHECK(!b.tx.transmitting());
    CHECK(!b.tx.tuning());
    b.pull(0);
    CHECK(b.ptt == std::vector<bool>({true, false}));

    // It switches itself off.
    CHECK(b.tx.startTune());
    b.pull(10);
    CHECK(b.tx.tuning());
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    b.pull(1);
    CHECK(!b.tx.transmitting());

    // Not while text is going out; and text takes over from Tune.
    b.tx.startTx();
    b.tx.sendText("RY");
    CHECK(!b.tx.startTune());
    CHECK(!b.tx.tuning());
    b.tx.abortTx();
    CHECK(b.tx.startTune());
    b.tx.startTx();
    CHECK(!b.tx.tuning());
    CHECK(b.tx.transmitting());
    b.echo.clear();
    b.tx.sendText("RY");
    while (b.tx.pending() > 0) b.pull(10);
    b.tx.stopTx();
    CHECK(b.runOut());
    CHECK_EQ(b.echo, std::string("RY"));
  }

  // ----------------------------------------------- the CW ID
  {
    TxConfig tc;
    tc.cwIdText = "N0CALL";
    tc.cwIdWpm = 40;
    tc.cwIdToneHz = 800;
    Bench b(tc);
    // On its own: a transmission that is only the ID.
    b.tx.sendCwId();
    CHECK(b.tx.transmitting());
    bool sawCw = false;
    for (int i = 0; i < 2000 && b.tx.transmitting(); ++i) {
      b.pull(10);
      sawCw = sawCw || b.tx.sendingCwId();
      if (b.tx.pending() == 0 && !b.tx.sendingCwId()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(sawCw);
    CHECK(!b.tx.transmitting());
    CHECK(!b.tx.sendingCwId());
    CHECK(b.echo.empty());
    CHECK(b.ptt == std::vector<bool>({true, false}));
    // The end of it is keyed tone at the ID's pitch, not the RTTY tones.
    CHECK(b.out.size() > 48000);
    {
      // The longest unbroken stretch of tone in the last 1.5 s is a dash: 3 dots of 30 ms.
      size_t from = b.out.size() - 72000, best = 0, bestAt = 0, run = 0;
      for (size_t i = from; i + 48 < b.out.size(); i += 48) {
        float pk = 0;
        for (size_t k = i; k < i + 48; ++k) pk = std::max(pk, std::fabs(b.out[k]));
        run = pk > 0.1f ? run + 48 : 0;
        if (run > best) { best = run; bestAt = i + 48 - run; }
      }
      CHECK(best > 3000 && best < 6000);
      if (best > 1000) CHECK(std::fabs(toneHz(b.out, bestAt + 200, bestAt + best - 200, 48000) - 800) < 25);
    }

    // After every transmission that sent something, when so set; not after an empty one.
    tc.cwIdAtEnd = true;
    Bench c(tc);
    c.tx.startTx();
    c.tx.sendText("TU");
    while (c.tx.pending() > 0) c.pull(10);
    c.tx.stopTx();
    sawCw = false;
    for (int i = 0; i < 2000 && c.tx.transmitting(); ++i) {
      c.pull(10);
      sawCw = sawCw || c.tx.sendingCwId();
      if (c.tx.pending() == 0 && !c.tx.sendingCwId()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(sawCw);
    CHECK(!c.tx.transmitting());
    CHECK_EQ(c.echo, std::string("TU"));
    c.tx.startTx();
    c.pull(30);
    c.tx.stopTx();
    sawCw = false;
    for (int i = 0; i < 2000 && c.tx.transmitting(); ++i) {
      c.pull(10);
      sawCw = sawCw || c.tx.sendingCwId();
      if (c.tx.pending() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(!sawCw);
    CHECK(!c.tx.transmitting());
    // No ID text: asking for one does nothing.
    Bench d;
    d.tx.sendCwId();
    CHECK(!d.tx.transmitting());
  }

  // ----------------------------------------------- other speeds, and a mode change
  {
    RttyParams q;
    q.baud = 75; q.shift = 850; q.markFreq = 1500;
    Bench b({}, q);
    b.tx.startTx();
    b.tx.sendText("RYRY 75 BAUD 123");
    while (b.tx.pending() > 0) b.pull(10);
    b.tx.stopTx();
    CHECK(b.runOut());
    CHECK_EQ(trim(demodulate(b.out, 48000, q, true)), std::string("RYRY 75 BAUD 123"));
    CHECK_EQ(b.echo, std::string("RYRY 75 BAUD 123"));
    // Changing the mode ends a transmission in progress.
    b.tx.startTx();
    b.tx.sendText("RYRYRYRYRYRY");
    b.pull(20);
    b.tx.setMode(ModemMode::Psk31);
    CHECK(!b.tx.transmitting());
    CHECK(b.tx.mode() == ModemMode::Psk31);
  }

  // ----------------------------------------------- an FSK port that is not there
  {
    AudioEngine engine;
    EventQueue events;
    Transmitter tx(&engine, nullptr, &events);
    TxConfig tc;
    tc.method = TxConfig::Method::FskDtr;
    tc.fskDevice = "/dev/gtty-no-such-port";
    std::string err;
    CHECK(!tx.configure(tc, RttyParams{}, err));
    CHECK(err.find("/dev/gtty-no-such-port") != std::string::npos);
  }

  // ----------------------------------------------- a rig backend slow to confirm PTT
  // The rig is keyed when the command goes out. What the backend does before it answers
  // must not hold the audio back: that is carrier with nothing on it.
  {
    using clock = std::chrono::steady_clock;
    using std::chrono::milliseconds;
    SlowRig rig;
    RigConfig rc;
    rc.enabled = true;
    rc.model = 1;
    std::string err;
    CHECK(rig.open(rc, err));
    AudioEngine engine;
    EventQueue events;
    Transmitter tx(&engine, &rig, &events);
    TxConfig tc;
    tc.pttLeadMs = 0;
    CHECK(tx.configure(tc, p, err));
    std::vector<float> buf(480);

    rig.answerMs = 2000;
    auto t0 = clock::now();
    tx.startTx();
    CHECK(clock::now() - t0 < milliseconds(1000));
    CHECK_EQ(rig.answers.load(), 0);          // the backend has not answered yet
    CHECK(rig.state().ptt);                    // and the rig is keyed
    CHECK(engine.txSource() != nullptr);
    if (engine.txSource()) {
      engine.txSource()->generate(buf.data(), buf.size());
      CHECK(peakOf(buf) > 0.1f);               // the preamble is going out
    }
    // PTT off does not overtake a PTT on that is still with the backend, and the caller
    // waits for neither.
    auto t1 = clock::now();
    tx.abortTx();
    CHECK(clock::now() - t1 < milliseconds(100));
    CHECK(!tx.transmitting());
    tx.waitForRig();
    CHECK_EQ(rig.answers.load(), 2);
    CHECK(clock::now() - t0 >= milliseconds(2000));
    CHECK(rig.take() == std::vector<std::string>({"ptt on", "ptt off"}));
    CHECK(!rig.state().ptt);

    // A backend that answers promptly is waited for, as before.
    rig.answerMs = 10;
    rig.answers = 0;
    tx.startTx();
    CHECK_EQ(rig.answers.load(), 1);
    CHECK(rig.state().ptt);
    tx.abortTx();
    tx.waitForRig();
    CHECK(!rig.state().ptt);
    bool failed = false;
    Event e;
    while (events.pop(e))
      if (auto* m = std::get_if<MessageEvent>(&e)) failed = failed || m->text.find("PTT failed") != std::string::npos;
    CHECK(!failed);
    rig.close();
  }

  // ----------------------------------------------- a rig backend slow at the end (issue #98)
  // PTT off and the mode restore each take the backend most of a second. The transmission
  // is over for gtty when the PTT command goes out: the receiver is unmuted then, and
  // nothing on the caller's thread waits for the answers.
  {
    using clock = std::chrono::steady_clock;
    using std::chrono::milliseconds;
    SlowRig rig;
    RigConfig rc;
    rc.enabled = true;
    rc.model = 1;
    std::string err;
    CHECK(rig.open(rc, err));
    CHECK(rig.RigControl::setMode("USB"));
    AudioEngine engine;
    EventQueue events;
    std::mutex mu;
    std::vector<bool> keyed;                   // onPtt calls in order
    clock::time_point unkeyedAt{};             // the last onPtt(false)
    auto keyedNow = [&] { std::lock_guard<std::mutex> lk(mu); return keyed; };
    auto pttEvents = [&] {
      std::vector<bool> v;
      Event e;
      while (events.pop(e))
        if (auto* k = std::get_if<PttEvent>(&e)) v.push_back(k->on);
      return v;
    };
    TxConfig tc;
    tc.pttLeadMs = 0;
    tc.txMode = "RTTY";
    std::vector<float> buf(480);
    {
      Transmitter tx(&engine, &rig, &events);
      tx.onPtt = [&](bool on) {
        std::lock_guard<std::mutex> lk(mu);
        keyed.push_back(on);
        if (!on) unkeyedAt = clock::now();
      };
      CHECK(tx.configure(tc, p, err));
      rig.offAnswerMs = 700;
      rig.modeAnswerMs = 0;
      tx.startTx();
      CHECK_EQ(rig.state().mode, std::string("RTTY"));
      rig.modeAnswerMs = 700;

      // A graceful stop: no tick waits for the rig, and the receiver is back at once.
      tx.sendText("RY");
      tx.stopTx();
      milliseconds longestTick{0};
      clock::time_point ended{};
      for (int i = 0; i < 3000 && tx.transmitting(); ++i) {
        if (engine.txSource()) engine.txSource()->generate(buf.data(), buf.size());
        if (tx.pending() == 0) std::this_thread::sleep_for(milliseconds(5));
        auto a = clock::now();
        tx.tick();
        ended = clock::now();
        longestTick = std::max(longestTick, std::chrono::duration_cast<milliseconds>(ended - a));
      }
      CHECK(!tx.transmitting());
      CHECK(longestTick < milliseconds(100));
      std::this_thread::sleep_for(milliseconds(100));
      CHECK(keyedNow() == std::vector<bool>({true, false}));     // unmuted, the backend still busy
      { std::lock_guard<std::mutex> lk(mu); CHECK(unkeyedAt - ended < milliseconds(100)); }
      CHECK(rig.take() == std::vector<std::string>({"mode RTTY", "ptt on", "ptt off"}));   // the mode not yet
      CHECK(pttEvents() == std::vector<bool>({true, false}));
      // Both calls reach the rig, PTT off first.
      tx.waitForRig();
      CHECK(rig.take() == std::vector<std::string>({"mode USB"}));
      CHECK_EQ(rig.state().mode, std::string("USB"));
      CHECK(!rig.state().ptt);

      // The next transmission starts while the last one's end is still with the backend:
      // the rig sees the end first, and the mode that is saved is the one restored.
      tx.startTx();
      auto a = clock::now();
      tx.abortTx();
      CHECK(clock::now() - a < milliseconds(100));
      tx.startTx();
      CHECK(tx.transmitting());
      CHECK(rig.state().ptt);
      CHECK(rig.take() == std::vector<std::string>({"mode RTTY", "ptt on", "ptt off", "mode USB", "mode RTTY", "ptt on"}));
      CHECK(keyedNow() == std::vector<bool>({true, false, true, false, true}));
      // Tune ends the same way.
      tx.abortTx();
      CHECK(tx.startTune());
      a = clock::now();
      tx.stopTx();
      CHECK(clock::now() - a < milliseconds(100));
      CHECK(!tx.transmitting());
      // Destroyed with the end of the transmission still queued: it reaches the rig first.
    }
    CHECK(rig.take() == std::vector<std::string>({"ptt off", "mode USB", "mode RTTY", "ptt on", "ptt off", "mode USB"}));
    CHECK(keyedNow() == std::vector<bool>({true, false, true, false, true, false, true, false}));
    CHECK(pttEvents() == std::vector<bool>({true, false, true, false, true, false}));
    CHECK_EQ(rig.state().mode, std::string("USB"));
    CHECK(!rig.state().ptt);
    rig.close();
  }

  TEST_MAIN_END();
}
