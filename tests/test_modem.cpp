// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Modulator -> channel (noise, frequency offset, resampling) -> demodulator.
#include <cmath>
#include <random>

#include "core/modem/correlator_demod.h"
#include "core/receiver.h"
#include "check.h"
#include "core/dsp/hf_channel.h"
#include "rtty_sim.h"

using namespace gtty;

int main() {
  const std::string msg = "CQ CQ DE W1AW W1AW 599 001 TEST K";
  RttyParams p;

  // Clean loopback at 48 kHz.
  {
    auto x = modulate(msg, p, 48000);
    auto got = trim(demodulate(x, 48000, p, true));
    CHECK_EQ(got, msg);
  }
  // Clean loopback at 44.1 kHz (resampler path) and 8 kHz.
  {
    auto x = modulate(msg, p, 44100);
    CHECK_EQ(trim(demodulate(x, 44100, p, true)), msg);
    auto x8 = modulate(msg, p, 8000);
    CHECK_EQ(trim(demodulate(x8, 8000, p, true)), msg);
  }
  // Other speeds / shifts / reverse.
  {
    RttyParams q = p; q.baud = 75; q.shift = 850; q.reverse = true; q.markFreq = 1500;
    auto x = modulate(msg, q, 48000);
    CHECK_EQ(trim(demodulate(x, 48000, q, true)), msg);
  }
  // Frequency offset: signal 40 Hz high; AFC should pull in.
  {
    RttyParams tx = p; tx.markFreq = p.markFreq + 40;
    auto x = modulate("RYRYRYRYRYRY " + msg, tx, 48000);
    DemodStatus st;
    auto got = demodulate(x, 48000, p, true, &st);
    CHECK(std::fabs(st.afcOffsetHz - 40) < 8);
    CHECK(got.find("599 001 TEST K") != std::string::npos);
  }
  // Noise: 10 dB SNR (3 kHz) should be near-perfect, 3 dB mostly readable.
  {
    auto x = modulate(msg, p, 48000);
    addNoise(x, 10.0, 48000, 1);
    auto got = demodulate(x, 48000, p, true);
    CHECK(errors(msg, got) <= 1);
    auto y = modulate(msg, p, 48000);
    addNoise(y, 3.0, 48000, 2);
    auto got3 = demodulate(y, 48000, p, true);
    std::printf("3 dB SNR: '%s' (%d errors)\n", trim(got3).c_str(), errors(msg, got3));
    CHECK(errors(msg, got3) <= 6);
  }
  // Optional spectral acquisition pulls in a signal beyond the phase AFC's capture range.
  {
    RttyParams tx = p; tx.markFreq += 150;
    auto x = modulate("RYRYRYRYRYRYRYRY " + msg + " " + msg, tx, 12000);
    EventQueue q;
    Receiver rx(nullptr, &q);
    DemodConfig c; c.params = p; c.afcRangeHz = 200; c.spectralAfc = true; c.afcGain = 0;
    rx.configure(c);
    for (size_t pos = 0; pos < x.size(); pos += 4096)
      rx.processSamples(x.data() + pos, std::min<size_t>(4096, x.size() - pos), 12000);
    CHECK(std::fabs(rx.bank().slot(0).demod->status().afcOffsetHz - 150) < 15);
    rx.finish();
    Event event;
    std::string decoded;
    while (q.pop(event))
      if (auto* text = std::get_if<RxTextEvent>(&event))
        if (text->slot == 0) decoded += text->text;
    CHECK(decoded.find(msg) != std::string::npos);
  }
  {
    std::vector<float> noise(12000 * 10, 0.f);
    addNoise(noise, 0, 12000, 71);
    EventQueue q;
    Receiver rx(nullptr, &q);
    DemodConfig c; c.params = p; c.afcRangeHz = 200; c.spectralAfc = true; c.afcGain = 0;
    rx.configure(c);
    for (size_t pos = 0; pos < noise.size(); pos += 2048)
      rx.processSamples(noise.data() + pos, std::min<size_t>(2048, noise.size() - pos), 12000);
    CHECK(std::fabs(rx.bank().slot(0).demod->status().afcOffsetHz) < 1e-9);
  }
  // An off-frequency carrier can be rejected by the optional adaptive filter.
  {
    auto signal = modulate(msg + " " + msg, p, 12000);
    for (size_t i = 0; i < signal.size(); ++i)
      signal[i] = 0.4f * signal[i] + std::sin(2 * M_PI * (p.spaceFreq() + 40) * i / 12000);
    auto receive = [&](bool enabled) {
      EventQueue q;
      Receiver rx(nullptr, &q);
      DemodConfig c; c.params = p; c.afc = false;
      rx.configure(c);
      rx.setAdaptiveNotch(enabled);
      for (size_t pos = 0; pos < signal.size(); pos += 2048)
        rx.processSamples(signal.data() + pos, std::min<size_t>(2048, signal.size() - pos), 12000);
      rx.finish();
      Event e; std::string got;
      while (q.pop(e)) if (auto* t = std::get_if<RxTextEvent>(&e)) if (t->slot == 0) got += t->text;
      return got;
    };
    const std::string expected = msg + " " + msg;
    CHECK(errors(expected, receive(false)) > 20);
    const std::string filtered = trim(receive(true));
    if (filtered != expected) std::printf("adaptive filter: '%s'\n", filtered.c_str());
    CHECK_EQ(filtered, expected);
  }
  // Receiver bank end to end with events.
  {
    EventQueue q;
    Receiver rx(nullptr, &q);
    DemodConfig c; c.params = p;
    rx.configure(c);
    auto x = modulate(msg, p, 48000);
    rx.processSamples(x.data(), x.size(), 48000);
    rx.flushEvents();
    std::vector<std::string> text(rx.bank().size() + 1);
    Event e;
    while (q.pop(e))
      if (auto* t = std::get_if<RxTextEvent>(&e)) text[t->slot] += t->text;
    for (size_t i = 0; i < rx.bank().size(); ++i) {
      if (!rx.bank().slot(i).enabled) continue;
      if (trim(text[i]) != msg) std::printf("slot %zu (%s): '%s'\n", i, rx.bank().slot(i).label.c_str(), trim(text[i]).c_str());
      CHECK_EQ(trim(text[i]), msg);
    }
    CHECK_EQ(trim(text[rx.voteSlot()]), msg);   // the merged stream
  }
  // Correlator engine: clean, offset and noisy.
  {
    DemodConfig c; c.params = p; c.sampleRate = Receiver::kInternalRate;
    auto x = modulate(msg, p, 48000);
    CorrelatorDemod d(c);
    CHECK_EQ(trim(demodulateWith(d, x, 48000)), msg);
    RttyParams q75 = p; q75.baud = 75; q75.shift = 850; q75.reverse = true; q75.markFreq = 1500;
    DemodConfig c75 = c; c75.params = q75;
    CorrelatorDemod d75(c75);
    CHECK_EQ(trim(demodulateWith(d75, modulate(msg, q75, 48000), 48000)), msg);
    RttyParams tx = p; tx.markFreq = p.markFreq + 40;
    CorrelatorDemod dOff(c);
    auto got = demodulateWith(dOff, modulate("RYRYRYRYRYRY " + msg, tx, 48000), 48000);
    CHECK(std::fabs(dOff.status().afcOffsetHz - 40) < 8);
    CHECK(got.find("599 001 TEST K") != std::string::npos);
    auto y = modulate(msg, p, 48000);
    addNoise(y, 3.0, 48000, 2);
    CorrelatorDemod dN(c);
    auto got3 = demodulateWith(dN, y, 48000);
    std::printf("correlator 3 dB SNR: '%s' (%d errors)\n", trim(got3).c_str(), errors(msg, got3));
    CHECK(errors(msg, got3) <= 6);
  }
  // One tone gone (a selective fade, a notch, a filter edge): AFC must keep still and
  // not follow what is left in the empty tone's filter. It walked 25 to 60 Hz off before
  // it took only a tone that is there, and the Correlator lost the signal with it.
  {
    DemodConfig c; c.params = p; c.sampleRate = Receiver::kInternalRate;
    std::string longMsg;
    for (int i = 0; i < 12; ++i) longMsg += msg + " ";
    for (int which = 0; which < 2; ++which) {
      auto x = attenuateTone(modulate(longMsg, p, 48000), 48000, which ? p.markFreq : p.spaceFreq(), 35);
      addNoise(x, 20.0, 48000, 3);
      MatchedFilterDemod a(c);
      CorrelatorDemod corr(c);
      const auto gotA = demodulateWith(a, x, 48000), gotC = demodulateWith(corr, x, 48000);
      std::printf("%s down 35 dB: AFC A %+.1f Hz, Correlator %+.1f Hz; errors A %d, Correlator %d of %zu\n", which ? "mark" : "space",
                  a.status().afcOffsetHz, corr.status().afcOffsetHz, errors(trim(longMsg), gotA), errors(trim(longMsg), gotC), longMsg.size());
      CHECK(std::fabs(a.status().afcOffsetHz) < 8);
      CHECK(std::fabs(corr.status().afcOffsetHz) < 8);
    }
  }
  TEST_MAIN_END();
}
