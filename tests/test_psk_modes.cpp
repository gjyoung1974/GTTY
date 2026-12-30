// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// What PSK has beyond plain PSK31 and PSK63: QPSK, the carrier detect that keeps noise
// off the screen, the IMD reading, and the PSK Skimmer.
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "check.h"
#include "core/dsp/spectrum.h"
#include "core/modem/psk_demod.h"
#include "core/modem/psk_modulator.h"
#include "core/modem/psk_skimmer.h"
#include "core/receiver.h"
#include "rtty_sim.h"

using namespace gtty;

namespace {

const double kFs = 12000;

// A transmission as the transmitter sends it: preamble, text, `idleSeconds` of idling,
// postamble, with half a second of silence before it and a second after.
std::vector<float> send(const std::string& text, double baud, bool qpsk, bool reverse, double carrierHz = 1500,
                        double idleSeconds = 0, float amplitude = 1.f) {
  PskModulator m(kFs);
  m.setCarrier(carrierHz);
  m.setBaud(baud);
  m.setQpsk(qpsk);
  m.setReverse(reverse);
  m.setAmplitude(amplitude);
  m.setPreamble(32);
  m.setIdleMode(PskModulator::Idle::Keepalive);
  std::vector<float> x(static_cast<size_t>(kFs / 2), 0.f), buf(240);
  auto run = [&] {
    m.generate(buf.data(), buf.size());
    x.insert(x.end(), buf.begin(), buf.end());
  };
  for (unsigned char c : text) m.queueChar(c);
  do run(); while (m.pending() > 0 || m.sendingChar());
  for (double t = 0; t < idleSeconds; t += buf.size() / kFs) run();
  m.queueCarrier(32);
  m.setIdleMode(PskModulator::Idle::Silence);
  do run(); while (m.busy());
  x.insert(x.end(), static_cast<size_t>(kFs), 0.f);
  return x;
}

// The text, and with `imd` the last status that had an IMD reading.
std::string receive(const std::vector<float>& x, PskConfig c, DemodStatus* imd = nullptr) {
  c.sampleRate = kFs;
  PskDemod d(c);
  std::string out;
  d.onChar = [&](char ch) { out.push_back(ch); };
  DemodStatus read;
  for (size_t p = 0; p < x.size(); p += 1024) {
    d.process(x.data() + p, std::min<size_t>(1024, x.size() - p));
    const DemodStatus s = d.status();
    if (s.imdValid) read = s;
  }
  if (imd) *imd = read;
  return out;
}

void add(std::vector<float>& to, const std::vector<float>& x, size_t at = 0) {
  if (to.size() < at + x.size()) to.resize(at + x.size(), 0.f);
  for (size_t i = 0; i < x.size(); ++i) to[at + i] += x[i];
}

}  // namespace

int main() {
  const std::string text = "CQ CQ de W1AW W1AW pse k\nThe quick brown fox jumps over the lazy dog 0123456789 599 73!";

  // QPSK, either sideband: clean both ways, and not read on the other sideband, where the
  // quarter turns go the wrong way round.
  for (bool lower : {false, true}) {
    PskConfig c;
    c.qpsk = true;
    c.reverse = lower;
    const auto x = send(text, 31.25, true, lower);
    const std::string got = receive(x, c);
    if (got.find(text) == std::string::npos) std::fprintf(stderr, "QPSK31 %s: got \"%s\"\n", lower ? "LSB" : "USB", got.c_str());
    CHECK(got.find(text) != std::string::npos);
    c.reverse = !lower;
    CHECK(errors(text, receive(x, c)) > static_cast<int>(text.size() / 2));
  }
  {
    PskConfig c;
    c.qpsk = true;
    c.baud = 62.5;
    CHECK(receive(send(text, 62.5, true, false), c).find(text) != std::string::npos);
    // Off frequency: AFC finds a QPSK signal as it does a BPSK one.
    c.baud = 31.25;
    for (double off : {-3.0, 3.0}) CHECK(receive(send(text, 31.25, true, false, 1500 + off), c).find(text) != std::string::npos);
    // BPSK is not read as QPSK nor QPSK as BPSK.
    CHECK(errors(text, receive(send(text, 31.25, false, false), c)) > static_cast<int>(text.size() / 2));
    CHECK(errors(text, receive(send(text, 31.25, true, false), PskConfig{})) > static_cast<int>(text.size() / 2));
  }
  // In noise, beside BPSK. SNR is in 3 kHz.
  for (double snr : {-5.0, -9.0}) {
    int q = 0, b = 0;
    for (unsigned seed = 1; seed <= 5; ++seed) {
      PskConfig c;
      auto y = send(text, 31.25, false, false);
      addNoise(y, snr, kFs, seed);
      b += errors(text, receive(y, c));
      c.qpsk = true;
      auto x = send(text, 31.25, true, false);
      addNoise(x, snr, kFs, seed);
      q += errors(text, receive(x, c));
    }
    std::printf("SNR %+.0f dB: QPSK31 %d, BPSK31 %d character errors in %zu\n", snr, q, b, 5 * text.size());
    if (snr > -6) CHECK(q <= 25);   // the start of a transmission, mostly: QPSK has no squelch tail to open on
    CHECK(b <= 12);
  }

  // Carrier detect. Noise alone printed a character every third of a second; now none,
  // with the squelch off, in BPSK and in QPSK.
  for (bool qpsk : {false, true}) {
    std::vector<float> noise(static_cast<size_t>(kFs * 600), 0.f);
    addNoise(noise, 0.0, kFs, qpsk ? 5 : 4);
    PskConfig c;
    c.qpsk = qpsk;
    const size_t with = receive(noise, c).size();
    c.dcd = false;
    const size_t without = receive(noise, c).size();
    std::printf("%s, ten minutes of noise: %zu characters, %zu without the carrier detect\n", qpsk ? "QPSK31" : "BPSK31", with, without);
    CHECK(with <= 2);
    CHECK(without > 100);
  }
  // Two transmissions with noise between them: both read, and nothing printed between.
  {
    const std::string one = "W1AW de K1ABC k", two = "K1ABC de W1AW 599 599 k";
    std::vector<float> x;
    add(x, send(one, 31.25, false, false));
    const size_t gap = x.size() + static_cast<size_t>(kFs * 30);
    add(x, send(two, 31.25, false, false), gap);
    addNoise(x, 0.0, kFs, 9);
    const std::string got = receive(x, PskConfig{});
    const size_t a = got.find(one), b = got.find(two);
    CHECK(a != std::string::npos && b != std::string::npos && b > a);
    std::printf("two transmissions 30 s apart at 0 dB: %zu characters besides them\n", got.size() - one.size() - two.size());
    CHECK(got.size() <= one.size() + two.size() + 4);
  }
  // A signal tuned in half way through has no preamble: it opens on how well it reads.
  {
    auto x = send(text + " " + text, 31.25, false, false);
    x.erase(x.begin(), x.begin() + static_cast<long>(kFs * 6));
    CHECK(receive(x, PskConfig{}).find("lazy dog 0123456789 599 73!") != std::string::npos);
  }

  // IMD, from a signal that idles: a transmitter with a cubic characteristic puts products
  // at three times the idle tones' distance from the carrier, of a size that follows from
  // the distortion. A clean signal reads far down; a weak one gives no reading.
  {
    const auto idle = send("CQ de W1AW", 31.25, false, false, 1500, 4.0);
    DemodStatus st;
    receive(idle, PskConfig{}, &st);
    std::printf("IMD of a clean signal: %.1f dB\n", st.imdDb);
    CHECK(st.imdValid && st.imdDb < -40);
    for (double k : {0.05, 0.2}) {
      auto x = idle;
      for (auto& v : x) v = static_cast<float>(v - k * v * v * v);
      const double a = 0.5;   // each of the two idle tones
      const double want = 20 * std::log10(0.75 * k * a * a * a / (a - 2.25 * k * a * a * a));
      receive(x, PskConfig{}, &st);
      std::printf("IMD with cubic distortion %.2f: %.1f dB, %.1f expected\n", k, st.imdDb, want);
      CHECK(st.imdValid && std::fabs(st.imdDb - want) < 1.5);
    }
    auto weak = idle;
    addNoise(weak, 0.0, kFs, 3);
    receive(weak, PskConfig{}, &st);
    CHECK(!st.imdValid || st.imdDb > -30);   // never a flattering figure out of the noise
    // Text all the way and no idling: nothing to measure.
    receive(send(text, 31.25, false, false), PskConfig{}, &st);
    if (st.imdValid) CHECK(st.imdDb < -30);
  }

  // The PSK Skimmer: three stations and a steady carrier in the passband, noise under them.
  {
    const std::map<double, std::string> stations = {
        {812.0, "CQ CQ de K1ABC K1ABC pse k"}, {1500.0, "W1AW de N0CALL ur 599 599 k"}, {2203.0, "CQ TEST DL1XYZ DL1XYZ"}};
    std::vector<float> x;
    size_t at = 0;
    for (const auto& [hz, t] : stations) {
      add(x, send(t + " " + t, 31.25, false, false, hz, 0.0, 0.3f), at);
      at += static_cast<size_t>(kFs * 1.7);   // they do not start together
    }
    for (size_t n = 0; n < x.size(); ++n) x[n] += 0.3f * static_cast<float>(std::cos(2 * M_PI * 1900.0 * n / kFs));
    x.resize(x.size() + static_cast<size_t>(kFs * 20), 0.f);   // and the band goes quiet
    addNoise(x, 10.0, kFs, 21);

    PskSkimmer sk;
    sk.configure(kFs, 31.25, false, false, 300, 3000);
    SpectrumAnalyzer sa(4096, kFs, 0.875);
    std::vector<float> db;
    std::map<int, std::string> heard;   // by carrier, to the nearest 10 Hz
    size_t most = 0;
    for (size_t p = 0; p + 480 <= x.size(); p += 480) {
      sk.process(x.data() + p, 480);
      if (sa.process(x.data() + p, 480, db)) sk.scan(db, sa.binHz());
      sk.collect([&](double hz, float, const std::string& t) { heard[static_cast<int>(std::lround(hz / 10))] += t; });
      most = std::max(most, sk.active());
    }
    for (const auto& [hz, t] : stations) {
      std::string got;
      for (int k = -1; k <= 1; ++k)
        if (auto it = heard.find(static_cast<int>(std::lround(hz / 10)) + k); it != heard.end()) got += it->second;
      if (got.find(t) == std::string::npos) std::fprintf(stderr, "skimmer at %.0f Hz: \"%s\"\n", hz, got.c_str());
      CHECK(got.find(t) != std::string::npos);
    }
    size_t elsewhere = 0;
    for (const auto& [k, t] : heard) {
      bool station = false;
      for (const auto& [hz, unused] : stations) station |= std::abs(k - static_cast<int>(std::lround(hz / 10))) <= 1;
      if (!station) elsewhere += t.size();
    }
    std::printf("PSK Skimmer: %zu decoders at most, %zu characters away from the three stations, %zu decoders left at the end\n",
                most, elsewhere, sk.active());
    CHECK(most >= 3 && most <= 8);
    CHECK(elsewhere <= 3);    // the carrier is no PSK signal
    CHECK(sk.active() <= 1);  // the decoders are given back when the signals have gone (the carrier's comes and goes)
  }

  // In the receiver: on in a PSK mode, its text comes as SkimmerTextEvents with the carrier.
  {
    EventQueue q;
    Receiver rx(nullptr, &q);
    rx.setMode(RxMode::Psk31);
    rx.setSkimmer(true, 300, 3000, 50);
    const std::string t = "CQ CQ de K1ABC K1ABC pse k";
    auto x = send(t + " " + t, 31.25, false, false, 1000);
    addNoise(x, 10.0, kFs, 2);
    for (size_t p = 0; p < x.size(); p += 480) rx.processSamples(x.data() + p, std::min<size_t>(480, x.size() - p), kFs);
    rx.flushEvents();
    std::string got;
    double where = 0;
    Event e;
    while (q.pop(e))
      if (auto* s = std::get_if<SkimmerTextEvent>(&e)) { got += s->text; where = s->markHz; }
    CHECK(got.find(t) != std::string::npos);
    CHECK(std::fabs(where - 1000) < 3);
  }
  TEST_MAIN_END();
}
