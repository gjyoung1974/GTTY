// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// PSK31 and PSK63: Varicode, the demodulator and the modulator on simulated signals, and
// the receiver's PSK modes.
#include <set>

#include "check.h"
#include "core/dsp/signal_center.h"
#include "core/log/adif.h"
#include "core/dsp/spectrum.h"
#include "core/modem/psk_demod.h"
#include "core/modem/psk_modulator.h"
#include "core/modem/varicode.h"
#include "psk_sim.h"
#include "rtty_sim.h"

using namespace gtty;

namespace {

std::string decodePsk(const std::vector<float>& x, double fs, const PskConfig& cfg, DemodStatus* st = nullptr) {
  PskDemod d(cfg);
  std::string out;
  d.onChar = [&](char c) { out.push_back(c); };
  Resampler rs(fs, cfg.sampleRate);
  std::vector<float> y;
  rs.process(x.data(), x.size(), y);
  for (size_t pos = 0; pos < y.size(); pos += 2048) d.process(y.data() + pos, std::min<size_t>(2048, y.size() - pos));
  if (st) *st = d.status();
  return out;
}

std::string receiverText(Receiver& rx, EventQueue& q, const std::vector<float>& x, double fs) {
  for (size_t pos = 0; pos < x.size(); pos += 4096) rx.processSamples(x.data() + pos, std::min<size_t>(4096, x.size() - pos), fs);
  rx.flushEvents();
  std::string out;
  Event e;
  while (q.pop(e))
    if (auto* t = std::get_if<RxTextEvent>(&e); t && t->slot == rx.primarySlot()) out += t->text;
  return out;
}

}  // namespace

int main() {
  // Varicode: 128 distinct codes, each starting and ending in 1 with no "00" inside.
  // The code uses every such word of up to nine bits (1, 1, 2, 3, 5, 8, 13, 21, 34 of
  // them by length) and forty of the ten-bit ones, which pins the table down well.
  {
    std::set<uint16_t> seen;
    int byLength[11] = {};
    for (int c = 0; c < 128; ++c) {
      const uint16_t code = varicode::encode(static_cast<unsigned char>(c));
      const int len = varicode::length(code);
      CHECK(len >= 1 && len <= 10);
      CHECK(code & 1);
      for (int i = 0; i + 1 < len; ++i) CHECK(((code >> i) & 3) != 0);
      CHECK(seen.insert(code).second);
      CHECK_EQ(varicode::decode(code), c);
      if (len <= 10) ++byLength[len];
    }
    const int want[11] = {0, 1, 1, 2, 3, 5, 8, 13, 21, 34, 40};
    for (int len = 1; len <= 10; ++len) CHECK_EQ(byLength[len], want[len]);
    // The codes everyone knows: the commonest characters are the shortest.
    CHECK_EQ(varicode::encode(' '), 0b1);
    CHECK_EQ(varicode::encode('e'), 0b11);
    CHECK_EQ(varicode::encode('t'), 0b101);
    CHECK_EQ(varicode::encode('o'), 0b111);
    CHECK_EQ(varicode::decode(0b100), -1);
    CHECK_EQ(varicode::decode(5000), -1);
    CHECK_EQ(varicode::encode(200), 0);
  }

  const std::string text = "CQ CQ de W1AW W1AW pse k\nThe quick brown fox jumps over the lazy dog 0123456789 599 73!";
  PskConfig cfg;
  cfg.carrierHz = 1500;

  // Clean signal, at the sound-card rates.
  for (double fs : {48000.0, 44100.0, 12000.0, 8000.0}) {
    DemodStatus st;
    std::string got = decodePsk(modulatePsk31(text, 1500, fs), fs, cfg, &st);
    if (got.find(text) == std::string::npos) std::fprintf(stderr, "fs %.0f: got \"%s\"\n", fs, got.c_str());
    CHECK(got.find(text) != std::string::npos);
    CHECK(st.quality > 0.8f);
    CHECK(std::fabs(st.afcOffsetHz) < 1.0);
  }

  // A short preamble still gets the first characters.
  {
    std::string got = decodePsk(modulatePsk31(text, 1500, 48000, 16), 48000, cfg);
    CHECK(got.find(text) != std::string::npos);
  }

  // Off frequency: AFC pulls it in; without AFC a small offset still decodes.
  for (double off : {-6.0, -3.0, 3.0, 6.0}) {
    DemodStatus st;
    std::string got = decodePsk(modulatePsk31(text, 1500 + off, 48000, 64), 48000, cfg, &st);
    if (got.find(text) == std::string::npos) std::fprintf(stderr, "offset %+.0f: got \"%s\"\n", off, got.c_str());
    CHECK(got.find(text) != std::string::npos);
    CHECK(std::fabs(st.afcOffsetHz - off) < 1.0);
  }
  {
    PskConfig c = cfg;
    c.afc = false;
    DemodStatus st;
    std::string got = decodePsk(modulatePsk31(text, 1502, 48000), 48000, c, &st);
    CHECK(got.find(text) != std::string::npos);
    CHECK_EQ(st.afcOffsetHz, 0.0);
  }

  // Noise. SNR is in 3 kHz, as for RTTY; PSK31 is about 31 Hz wide, so 0 dB is easy.
  for (double snr : {0.0, -5.0}) {
    int err = 0;
    for (unsigned seed = 1; seed <= 3; ++seed) {
      auto x = modulatePsk31(text, 1500, 48000, 64);
      addNoise(x, snr, 48000, seed);
      err += errors(text, decodePsk(x, 48000, cfg));
    }
    std::printf("SNR %+.0f dB: %d character errors in %zu\n", snr, err, 3 * text.size());
    CHECK(err == 0);
  }
  {
    int err = 0;
    for (unsigned seed = 1; seed <= 3; ++seed) {
      auto x = modulatePsk31(text, 1500, 48000, 64);
      addNoise(x, -9.0, 48000, seed);
      err += errors(text, decodePsk(x, 48000, cfg));
    }
    std::printf("SNR -9 dB: %d character errors in %zu\n", err, 3 * text.size());
    CHECK(err <= 12);
  }

  // Squelch: noise alone prints nothing, the signal does.
  {
    PskConfig c = cfg;
    c.squelch = 0.4f;
    std::vector<float> noise(48000 * 20, 0.f);
    addNoise(noise, 0.0, 48000, 7);
    DemodStatus st;
    CHECK(decodePsk(noise, 48000, c, &st).empty());
    CHECK(st.squelched);
    auto x = modulatePsk31(text, 1500, 48000, 64);
    addNoise(x, 0.0, 48000, 8);
    CHECK(decodePsk(x, 48000, c).find("quick brown fox") != std::string::npos);
  }

  // The receiver in PSK31 mode prints on its primary slot, and RTTY is back afterwards.
  {
    EventQueue q;
    Receiver rx(nullptr, &q);
    PskConfig c = cfg;
    c.carrierHz = 1000;
    rx.configurePsk(c);
    rx.setMode(RxMode::Psk31);
    CHECK(rx.mode() == RxMode::Psk31);
    std::string got = receiverText(rx, q, modulatePsk31(text, 1000, 48000), 48000);
    if (got.find(text) == std::string::npos) std::fprintf(stderr, "receiver: got \"%s\"\n", got.c_str());
    CHECK(got.find(text) != std::string::npos);

    // An RTTY signal means nothing to it.
    RttyParams p;
    std::string none = receiverText(rx, q, modulate("RYRYRY THE QUICK BROWN FOX", p, 48000), 48000);
    CHECK(none.find("QUICK") == std::string::npos);

    rx.setMode(RxMode::Rtty);
    std::string rtty = receiverText(rx, q, modulate("RYRYRY THE QUICK BROWN FOX", p, 48000), 48000);
    if (rtty.find("RYRYRY THE QUICK BROWN") == std::string::npos) std::fprintf(stderr, "rtty: got \"%s\"\n", rtty.c_str());
    CHECK(rtty.find("RYRYRY THE QUICK BROWN") != std::string::npos);   // the vote is in step with the engines again
    std::string psk = receiverText(rx, q, modulatePsk31(text, 1000, 48000), 48000);
    CHECK(psk.find("quick") == std::string::npos);
  }

  // The modulator, heard by the demodulator: preamble, text as typed, idle, more text, postamble.
  {
    const double fs = 48000;
    PskModulator mod(fs);
    mod.setCarrier(1200);
    mod.setAmplitude(0.5f);
    mod.setPreamble(32);
    mod.setIdleMode(PskModulator::Idle::Keepalive);
    std::vector<float> out, buf(480);
    auto run = [&](double seconds) {
      for (size_t n = 0; n < seconds * fs; n += buf.size()) {
        mod.generate(buf.data(), buf.size());
        out.insert(out.end(), buf.begin(), buf.end());
      }
    };
    auto drain = [&] { while (mod.pending() > 0 || mod.sendingChar()) run(0.01); };
    CHECK(!mod.busy());
    run(0.2);                       // idle before any text: carrier up, reversals
    CHECK(mod.busy());
    CHECK(!mod.sendingChar());
    for (unsigned char c : text) CHECK(mod.queueChar(c));
    CHECK(!mod.queueChar(200));     // not ASCII
    CHECK(mod.pending() == text.size());
    drain();
    run(1.0);                       // the operator pauses: reversals
    for (unsigned char c : std::string(" de N0CALL k")) mod.queueChar(c);
    drain();
    mod.queueCarrier(32);
    mod.setIdleMode(PskModulator::Idle::Silence);
    while (mod.busy()) run(0.01);
    const size_t end = out.size();
    run(0.3);
    // Silent once it has run out, never above the set level, and no step at the end.
    float peak = 0, tail = 0, endStep = 0;
    for (size_t i = 0; i < out.size(); ++i) {
      peak = std::max(peak, std::fabs(out[i]));
      if (i >= end) tail = std::max(tail, std::fabs(out[i]));
    }
    for (size_t i = end - 480; i < end; ++i) endStep = std::max(endStep, std::fabs(out[i]));
    CHECK(peak <= 0.5f + 1e-4f && peak > 0.49f);
    CHECK_EQ(tail, 0.f);
    CHECK(endStep < 0.05f);
    // What was echoed is what was queued.
    uint8_t sent[512];
    const size_t n = mod.takeSentChars(sent, sizeof sent);
    CHECK(std::string(reinterpret_cast<const char*>(sent), n) == text + " de N0CALL k");
    // Decodes, and the pause prints nothing.
    PskConfig c = cfg;
    c.carrierHz = 1200;
    std::string got = decodePsk(out, fs, c);
    if (got.find(text + " de N0CALL k") == std::string::npos) std::fprintf(stderr, "modulator: got \"%s\"\n", got.c_str());
    CHECK(got.find(text + " de N0CALL k") != std::string::npos);
    // The shaping keeps it narrow: next to nothing beyond 100 Hz from the carrier.
    SpectrumAnalyzer sa(16384, fs, 0.5);
    std::vector<float> db;
    std::vector<double> sum;
    for (size_t pos = 0; pos + 4096 <= end; pos += 4096) {
      if (!sa.process(out.data() + pos, 4096, db)) continue;
      if (sum.empty()) sum.assign(db.size(), 0.0);
      for (size_t k = 0; k < db.size(); ++k) sum[k] += std::pow(10.0, db[k] / 10.0);
    }
    double in = 0, outside = 0;
    for (size_t k = 0; k < sum.size(); ++k) (std::fabs(k * sa.binHz() - 1200) <= 100 ? in : outside) += sum[k];
    std::printf("modulator: %.1f dB of the power is beyond 100 Hz from the carrier\n", 10 * std::log10(outside / in));
    CHECK(outside < in * 1e-4);

    // Tune: a steady carrier, no reversals to decode.
    PskModulator tune(fs);
    tune.setCarrier(1200);
    tune.setIdleMode(PskModulator::Idle::Carrier);
    std::vector<float> t(static_cast<size_t>(fs));
    tune.generate(t.data(), t.size());
    float lo = 1;
    for (size_t i = t.size() / 2; i + 40 < t.size(); i += 40) {
      float m = 0;
      for (size_t j = 0; j < 40; ++j) m = std::max(m, std::fabs(t[i + j]));
      lo = std::min(lo, m);
    }
    CHECK(lo > 0.49f);   // the envelope never dips
  }

  // PSK63: the same modem at twice the symbol rate.
  {
    PskConfig c63 = cfg;
    c63.baud = 62.5;
    for (double fs : {48000.0, 44100.0, 12000.0, 8000.0}) {
      DemodStatus st;
      std::string got = decodePsk(modulatePsk63(text, 1500, fs), fs, c63, &st);
      if (got.find(text) == std::string::npos) std::fprintf(stderr, "PSK63 fs %.0f: got \"%s\"\n", fs, got.c_str());
      CHECK(got.find(text) != std::string::npos);
      CHECK(st.quality > 0.8f);
      CHECK(std::fabs(st.afcOffsetHz) < 1.0);
    }
    // AFC pulls in twice as far as in PSK31.
    for (double off : {-12.0, -6.0, 6.0, 12.0}) {
      DemodStatus st;
      std::string got = decodePsk(modulatePsk63(text, 1500 + off, 48000, 64), 48000, c63, &st);
      if (got.find(text) == std::string::npos) std::fprintf(stderr, "PSK63 offset %+.0f: got \"%s\"\n", off, got.c_str());
      CHECK(got.find(text) != std::string::npos);
      CHECK(std::fabs(st.afcOffsetHz - off) < 1.5);
    }
    // Twice the bandwidth: the same error rate needs 3 dB more signal than PSK31.
    for (double snr : {0.0, -2.0}) {
      int err = 0;
      for (unsigned seed = 1; seed <= 3; ++seed) {
        auto x = modulatePsk63(text, 1500, 48000, 64);
        addNoise(x, snr, 48000, seed);
        err += errors(text, decodePsk(x, 48000, c63));
      }
      std::printf("PSK63 SNR %+.0f dB: %d character errors in %zu\n", snr, err, 3 * text.size());
      CHECK(err == 0);
    }
    // One mode does not read the other.
    CHECK(decodePsk(modulatePsk31(text, 1500, 48000), 48000, c63).find("quick") == std::string::npos);
    CHECK(decodePsk(modulatePsk63(text, 1500, 48000), 48000, cfg).find("quick") == std::string::npos);

    // The receiver takes the symbol rate from the mode, whatever the configuration says.
    EventQueue q;
    Receiver rx(nullptr, &q);
    PskConfig c = cfg;
    c.carrierHz = 1000;
    rx.setMode(RxMode::Psk63);
    rx.configurePsk(c);
    CHECK_EQ(rx.pskConfig().baud, 62.5);
    std::string got = receiverText(rx, q, modulatePsk63(text, 1000, 48000), 48000);
    if (got.find(text) == std::string::npos) std::fprintf(stderr, "PSK63 receiver: got \"%s\"\n", got.c_str());
    CHECK(got.find(text) != std::string::npos);
    rx.setMode(RxMode::Psk31);
    CHECK_EQ(rx.pskConfig().baud, 31.25);
    got = receiverText(rx, q, modulatePsk31(text, 1000, 48000), 48000);
    CHECK(got.find(text) != std::string::npos);
    CHECK(receiverText(rx, q, modulatePsk63(text, 1000, 48000), 48000).find("quick") == std::string::npos);

    // The modulator at 62.5 baud: decodes, takes half the time, and stays narrow.
    const double fs = 48000;
    PskModulator mod(fs);
    mod.setBaud(62.5);
    mod.setCarrier(1200);
    mod.setPreamble(32);
    mod.setIdleMode(PskModulator::Idle::Keepalive);
    for (unsigned char ch : text) mod.queueChar(ch);
    std::vector<float> out, buf(480);
    auto run = [&] { mod.generate(buf.data(), buf.size()); out.insert(out.end(), buf.begin(), buf.end()); };
    while (mod.pending() > 0 || mod.sendingChar()) run();
    mod.queueCarrier(32);
    mod.setIdleMode(PskModulator::Idle::Silence);
    while (mod.busy()) run();
    const size_t end = out.size();
    for (int i = 0; i < 30; ++i) run();
    int bits = 0;
    for (unsigned char ch : text) bits += varicode::length(varicode::encode(ch)) + 2;
    const double expect = (1 + 32 + bits + 32 + 1) / 62.5;   // ramp, preamble, text, postamble, ramp
    CHECK(std::fabs(end / fs - expect) < 0.1);
    PskConfig cm = c63;
    cm.carrierHz = 1200;
    got = decodePsk(out, fs, cm);
    if (got.find(text) == std::string::npos) std::fprintf(stderr, "PSK63 modulator: got \"%s\"\n", got.c_str());
    CHECK(got.find(text) != std::string::npos);
    SpectrumAnalyzer sa(16384, fs, 0.5);
    std::vector<float> db;
    std::vector<double> sum;
    for (size_t pos = 0; pos + 4096 <= end; pos += 4096) {
      if (!sa.process(out.data() + pos, 4096, db)) continue;
      if (sum.empty()) sum.assign(db.size(), 0.0);
      for (size_t k = 0; k < db.size(); ++k) sum[k] += std::pow(10.0, db[k] / 10.0);
    }
    double in = 0, outside = 0;
    for (size_t k = 0; k < sum.size(); ++k) (std::fabs(k * sa.binHz() - 1200) <= 200 ? in : outside) += sum[k];
    std::printf("PSK63 modulator: %.1f dB of the power is beyond 200 Hz from the carrier\n", 10 * std::log10(outside / in));
    CHECK(outside < in * 1e-4);
  }

  // The modes by name: gtty's and fldigi's, in any case.
  {
    ModemMode m = ModemMode::Rtty;
    CHECK(modemFromName("PSK63", m) && m == ModemMode::Psk63);
    CHECK(modemFromName("bpsk31", m) && m == ModemMode::Psk31);
    CHECK(modemFromName("BPSK63", m) && m == ModemMode::Psk63);
    CHECK(modemFromName("rtty", m) && m == ModemMode::Rtty);
    CHECK(!modemFromName("PSK", m));
    CHECK(!modemFromName("PSK631", m));
    CHECK(!modemFromName("", m));
    for (const auto& i : kModemTable) {
      CHECK(modemFromName(i.name, m) && m == i.mode);
      CHECK(modemFromName(i.fldigiName, m) && m == i.mode);
    }
    CHECK(!isPsk(ModemMode::Rtty));
    CHECK_EQ(pskBaud(ModemMode::Psk31), 31.25);
    CHECK_EQ(pskBaud(ModemMode::Psk63), 62.5);
  }

  // A PSK31 QSO in ADIF is MODE PSK with SUBMODE PSK31; RTTY has no submode.
  {
    Qso q;
    q.call = "W1AW";
    q.timeUtc = "2026-11-29 12:34:56";
    q.mode = modemModeName(ModemMode::Psk31);
    const std::string psk = adifRecord(q, "N0CALL", "", AdifStyle::Wsjtx);
    CHECK(psk.find("<mode:3>PSK<submode:5>PSK31") != std::string::npos);
    CHECK(adifRecord(q, "N0CALL", "", AdifStyle::Fldigi).find("<MODE:3>PSK<SUBMODE:5>PSK31") != std::string::npos);
    q.mode = modemModeName(ModemMode::Rtty);
    const std::string rtty = adifRecord(q, "N0CALL", "", AdifStyle::Wsjtx);
    CHECK(rtty.find("<mode:4>RTTY") != std::string::npos);
    CHECK(rtty.find("submode") == std::string::npos);
    CHECK_EQ(std::string(fldigiModemName(ModemMode::Psk31)), std::string("BPSK31"));
    q.mode = modemModeName(ModemMode::Psk63);
    CHECK(adifRecord(q, "N0CALL", "", AdifStyle::Wsjtx).find("<mode:3>PSK<submode:5>PSK63") != std::string::npos);
    CHECK_EQ(std::string(fldigiModemName(ModemMode::Psk63)), std::string("BPSK63"));
    // A mode gtty has no modem for is passed on as it is.
    std::string mode, submode;
    adifMode("FT8", mode, submode);
    CHECK(mode == "FT8" && submode.empty());
  }

  // Click to tune: the centre of a signal clicked near, from the averaged spectrum the
  // waterfall keeps. Idle (two lines 31 Hz apart, nothing at the carrier) and with text.
  for (const std::string& sent : {std::string(), text}) {
    auto x = modulatePsk31(sent, 1437, 12000, 256);
    addNoise(x, 5.0, 12000, 3);
    SpectrumAnalyzer sa(4096, 12000, 0.875);
    std::vector<float> db, avg;
    for (size_t pos = 0; pos + 512 <= x.size(); pos += 512) {
      if (!sa.process(x.data() + pos, 512, db)) continue;
      if (avg.empty()) avg.assign(db.size(), 0.f);
      for (size_t k = 0; k < db.size(); ++k) avg[k] += 0.1f * (std::pow(10.f, db[k] / 10.f) - avg[k]);
    }
    CHECK(!avg.empty());
    std::vector<float> sorted = avg;
    std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
    const float noise = sorted[sorted.size() / 2];
    for (double click : {1407.0, 1425.0, 1437.0, 1450.0, 1467.0}) {
      const double c = signalCenterNear(avg, sa.binHz(), click, noise);
      if (std::fabs(c - 1437) >= 4) std::fprintf(stderr, "click %.0f (%s): centre %.1f\n", click, sent.empty() ? "idle" : "text", c);
      CHECK(std::fabs(c - 1437) < 4);   // well inside what AFC pulls in
    }
    // Nothing there: the click stands.
    CHECK_EQ(signalCenterNear(avg, sa.binHz(), 2400.0, noise), 2400.0);
  }

  // The same for PSK63, whose idle lines are 62.5 Hz apart.
  for (const std::string& sent : {std::string(), text}) {
    auto x = modulatePsk63(sent, 1437, 12000, 512);
    addNoise(x, 5.0, 12000, 3);
    SpectrumAnalyzer sa(4096, 12000, 0.875);
    std::vector<float> db, avg;
    for (size_t pos = 0; pos + 512 <= x.size(); pos += 512) {
      if (!sa.process(x.data() + pos, 512, db)) continue;
      if (avg.empty()) avg.assign(db.size(), 0.f);
      for (size_t k = 0; k < db.size(); ++k) avg[k] += 0.1f * (std::pow(10.f, db[k] / 10.f) - avg[k]);
    }
    CHECK(!avg.empty());
    std::vector<float> sorted = avg;
    std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
    const float noise = sorted[sorted.size() / 2];
    for (double click : {1380.0, 1410.0, 1437.0, 1465.0, 1495.0}) {
      const double c = signalCenterNear(avg, sa.binHz(), click, noise, 62.5);
      if (std::fabs(c - 1437) >= 8) std::fprintf(stderr, "PSK63 click %.0f (%s): centre %.1f\n", click, sent.empty() ? "idle" : "text", c);
      CHECK(std::fabs(c - 1437) < 8);
    }
  }

  TEST_MAIN_END();
}
