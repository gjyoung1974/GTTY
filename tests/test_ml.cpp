// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The maximum-likelihood engine (src/core/modem/ml_demod.cpp) on simulated signals: what
// any engine must do, and what this one is for (fades, noise between transmissions).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "core/modem/correlator_demod.h"
#include "core/dsp/hf_channel.h"
#include "core/modem/ml_demod.h"
#include "check.h"
#include "rtty_sim.h"

using namespace gtty;

namespace {

// Edits (substitutions, deletions, insertions) that turn `got` into `want`.
int editDistance(const std::string& want, const std::string& got) {
  std::vector<int> prev(got.size() + 1), cur(got.size() + 1);
  for (size_t j = 0; j <= got.size(); ++j) prev[j] = static_cast<int>(j);
  for (size_t i = 1; i <= want.size(); ++i) {
    cur[0] = static_cast<int>(i);
    for (size_t j = 1; j <= got.size(); ++j)
      cur[j] = std::min({prev[j - 1] + (want[i - 1] != got[j - 1]), prev[j] + 1, cur[j - 1] + 1});
    prev.swap(cur);
  }
  return prev[got.size()];
}

// Text sent the way the transmitter does it, with half a second of diddles (LTRS) or of
// steady mark before and after. With `gaps`, every character is followed by a pause of
// that many character periods (taken in turn): typing by hand, on a steady mark.
std::vector<float> send(const std::string& text, const RttyParams& p, double fs, RttyModulator::Idle idle,
                        const std::vector<double>& gaps = {}) {
  RttyModulator mod(fs, p);
  mod.setIdleMode(idle);
  mod.setAmplitude(1.0f);
  BaudotEncoder enc(p.variant);
  std::vector<float> out, buf(64);
  auto run = [&](double seconds) {
    for (size_t n = static_cast<size_t>(seconds * fs); n > 0;) {
      const size_t m = std::min(n, buf.size());
      mod.generate(buf.data(), m);
      out.insert(out.end(), buf.begin(), buf.begin() + m);
      n -= m;
    }
  };
  run(0.5);
  size_t i = 0;
  for (uint8_t c : enc.encode(text)) {
    mod.queueCode(c);
    if (gaps.empty()) continue;   // back to back
    while (mod.pending() > 0 || mod.busy()) run(buf.size() / fs);
    run(gaps[i++ % gaps.size()] * p.charPeriod());
  }
  while (mod.pending() > 0 || mod.busy()) run(buf.size() / fs);
  run(0.5);
  return out;
}

// The same text with each tone at a level of its own: a selective fade that stays on one
// tone, a notch, the edge of the receiver's filter. Half a second of mark before and after.
std::vector<float> sendUneven(const std::string& text, const RttyParams& p, double fs, double markLevel, double spaceLevel) {
  BaudotEncoder enc(p.variant);
  std::vector<std::pair<bool, double>> keying = {{true, 0.5 * p.baud}};   // mark or space, for so many bits
  for (uint8_t c : enc.encode(text)) {
    keying.push_back({false, 1.0});
    for (int k = 0; k < 5; ++k) keying.push_back({((c >> k) & 1) != 0, 1.0});
    keying.push_back({true, p.stopBits});
  }
  keying.push_back({true, 0.5 * p.baud});
  std::vector<float> out;
  double phase = 0, due = 0;
  for (const auto& [mark, bits] : keying) {
    due += bits * fs / p.baud;
    const double w = 2.0 * M_PI * (mark ? p.markFreq : p.spaceFreq()) / fs, level = mark ? markLevel : spaceLevel;
    while (static_cast<double>(out.size()) < due) {
      out.push_back(static_cast<float>(level * std::sin(phase)));
      phase += w;
    }
  }
  return out;
}

// Flat fades: every `every` seconds the signal goes down by `depthDb` for `length` seconds,
// with raised-cosine edges of a tenth of a second.
void fade(std::vector<float>& x, double fs, double every, double length, double depthDb) {
  const double floor = std::pow(10.0, -depthDb / 20.0), edge = 0.1;
  for (size_t n = 0; n < x.size(); ++n) {
    const double t = std::fmod(n / fs, every);
    double down = 0;   // 0 full level .. 1 in the fade
    if (t < edge) down = 0.5 - 0.5 * std::cos(M_PI * t / edge);
    else if (t < length) down = 1;
    else if (t < length + edge) down = 0.5 + 0.5 * std::cos(M_PI * (t - length) / edge);
    x[n] *= static_cast<float>(1.0 - down * (1.0 - floor));
  }
}

std::string longText(int lines) {
  std::string s;
  for (int i = 0; i < lines; ++i) {
    char n[8];
    std::snprintf(n, sizeof n, "%02d ", i);
    s += std::string(n) + "THE QUICK BROWN FOX JUMPED OVER THE LAZY DOGS BACK. TEST DE W6IWI\r\n";
  }
  return s;
}

template <class Demod>
std::string decodeWith(const std::vector<float>& x, double fs, const RttyParams& p, DemodStatus* status = nullptr) {
  DemodConfig c;
  c.params = p;
  c.sampleRate = Receiver::kInternalRate;
  Demod d(c);
  std::string got = demodulateWith(d, x, fs);
  if (status) *status = d.status();
  return got;
}

}  // namespace

int main() {
  const double fs = 48000;
  RttyParams p;
  const std::string msg = "CQ CQ TEST DE W1AW W1AW 599 001 TEST K";

  // Clean, as the other engines: diddles, a steady mark, silence around the text.
  CHECK_EQ(trim(decodeWith<MlDemod>(modulate(msg, p, fs), fs, p)), msg);
  CHECK_EQ(trim(decodeWith<MlDemod>(send(msg, p, fs, RttyModulator::Idle::Diddle), fs, p)), msg);
  CHECK_EQ(trim(decodeWith<MlDemod>(send(msg, p, fs, RttyModulator::Idle::Mark), fs, p)), msg);

  // 75 baud, 850 Hz shift, reversed.
  {
    RttyParams q = p; q.baud = 75; q.shift = 850; q.reverse = true; q.markFreq = 1500;
    CHECK_EQ(trim(decodeWith<MlDemod>(modulate(msg, q, fs), fs, q)), msg);
  }

  // One and two stop bits: the character period is learned, not assumed.
  for (double stop : {1.0, 2.0}) {
    RttyParams q = p; q.stopBits = stop;
    const std::string text = longText(3);
    const std::string got = decodeWith<MlDemod>(send(text, q, fs, RttyModulator::Idle::Diddle), fs, p);
    std::printf("%.0f stop bit(s): %d errors in %zu\n", stop, editDistance(trim(text), trim(got)), text.size());
    CHECK_EQ(trim(got), trim(text));
  }

  // Typed by hand: every character after a pause of its own, from none to four characters.
  {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> gap(0.0, 4.0);
    std::vector<double> gaps(97);
    for (auto& g : gaps) g = rng() % 4 == 0 ? 0.0 : gap(rng);
    const std::string text = longText(2);
    const std::string got = decodeWith<MlDemod>(send(text, p, fs, RttyModulator::Idle::Mark, gaps), fs, p);
    std::printf("typed by hand: %d errors in %zu\n", editDistance(trim(text), trim(got)), text.size());
    if (trim(got) != trim(text)) std::printf("  '%s'\n", trim(got).c_str());
    CHECK_EQ(trim(got), trim(text));
  }

  // 40 Hz off: AFC finds it.
  {
    RttyParams tx = p; tx.markFreq = p.markFreq + 40;
    DemodStatus st;
    const std::string got = decodeWith<MlDemod>(modulate("RYRYRYRYRYRY " + msg, tx, fs), fs, p, &st);
    std::printf("40 Hz off: AFC %.1f Hz\n", st.afcOffsetHz);
    CHECK(std::fabs(st.afcOffsetHz - 40) < 8);
    CHECK(got.find("599 001 TEST K") != std::string::npos);
  }

  // Tuned in during a transmission of RYRY, which reads well in more than one framing.
  {
    std::string text;
    for (int i = 0; i < 12; ++i) text += "RYRYRYRYRY";
    text += " " + msg;
    auto x = send(text, p, fs, RttyModulator::Idle::Diddle);
    x.erase(x.begin(), x.begin() + static_cast<size_t>(fs * 1.234));
    const std::string got = decodeWith<MlDemod>(x, fs, p);
    const size_t at = got.find("RYRYRYRYRYRYRYRYRYRY");
    std::printf("tuned in late: in step after %zu characters\n", at);
    if (at > 3 || got.find("RYRYRY " + msg) == std::string::npos) std::printf("  '%s'\n", got.c_str());
    CHECK(at <= 3);   // right from the first characters on
    CHECK(got.find("RYRYRY " + msg) != std::string::npos);
    CHECK(got.size() > 100);   // and none of the run lost: 120 were sent, less the 7 cut off
  }

  // Noise: with the other engines at 3 dB, and the error rates side by side lower down.
  {
    auto y = modulate(msg, p, fs);
    addNoise(y, 3.0, fs, 2);
    const std::string got = decodeWith<MlDemod>(y, fs, p);
    std::printf("3 dB SNR: '%s' (%d errors)\n", trim(got).c_str(), editDistance(msg, trim(got)));
    CHECK(editDistance(msg, trim(got)) <= 6);
  }
  const std::string text = longText(12);
  std::printf("\n%-34s %10s %10s\n", "errors in 852 characters", "Correlator", "ML");
  for (double snr : {6.0, 3.0, 0.0, -2.0}) {
    auto y = send(text, p, fs, RttyModulator::Idle::Diddle);
    addNoise(y, snr, fs, 11);
    const int corr = editDistance(trim(text), trim(decodeWith<CorrelatorDemod>(y, fs, p)));
    const int ml = editDistance(trim(text), trim(decodeWith<MlDemod>(y, fs, p)));
    char label[64];
    std::snprintf(label, sizeof label, "steady signal, %+.0f dB SNR", snr);
    std::printf("%-34s %10d %10d\n", label, corr, ml);
    CHECK(ml <= corr + 4);   // no worse on a steady signal
  }

  // Fades, what the engine is for: 0.4 s out of every 2.5 s the signal is 25 dB down, in
  // noise 12 dB under the full signal. The characters in the fade are lost to any decoder;
  // the ones after it are not, if the timing was kept.
  for (double depth : {15.0, 25.0}) {
    auto y = send(text, p, fs, RttyModulator::Idle::Diddle);
    fade(y, fs, 2.5, 0.4, depth);
    addNoise(y, 12.0, fs, 5);
    const int corr = editDistance(trim(text), trim(decodeWith<CorrelatorDemod>(y, fs, p)));
    const int ml = editDistance(trim(text), trim(decodeWith<MlDemod>(y, fs, p)));
    char label[64];
    std::snprintf(label, sizeof label, "fades of %.0f dB, 12 dB SNR", depth);
    std::printf("%-34s %10d %10d\n", label, corr, ml);
    CHECK(ml < corr);
  }

  // One tone 20 dB under the other. Mark envelope minus space envelope says nothing on
  // the bits the weak tone carries (read that way, two characters in three were wrong on
  // tests/bench_channel); with each tone read against its own level the strong one
  // decides alone.
  for (int which = 0; which < 2; ++which) {
    const std::string text = longText(3);
    auto x = sendUneven(text, p, fs, which ? 0.1 : 1.0, which ? 1.0 : 0.1);
    addNoise(x, 6.0, fs, 21);
    const int ml = editDistance(trim(text), trim(decodeWith<MlDemod>(x, fs, p)));
    std::printf("%s 20 dB down, 6 dB SNR: %d errors in %zu\n", which ? "mark" : "space", ml, text.size());
    CHECK(ml <= 6);
  }

  // Nothing but noise for two minutes: next to nothing printed.
  {
    std::vector<float> noise(static_cast<size_t>(fs * 120), 0.f);
    addNoise(noise, 0.0, fs, 3);
    const std::string got = decodeWith<MlDemod>(noise, fs, p);
    std::printf("two minutes of noise: %zu characters\n", got.size());
    CHECK(got.size() <= 6);
  }

  // After a transmission the noise is not printed either, and the next one is found.
  {
    auto x = send(msg, p, fs, RttyModulator::Idle::Diddle);
    std::vector<float> gap(static_cast<size_t>(fs * 20), 0.f);
    auto y = x;
    y.insert(y.end(), gap.begin(), gap.end());
    y.insert(y.end(), x.begin(), x.end());
    addNoise(y, 10.0, fs, 9);
    const std::string got = decodeWith<MlDemod>(y, fs, p);
    const size_t first = got.find(msg), second = got.rfind(msg);
    CHECK(first != std::string::npos && second != std::string::npos && second > first);
    std::printf("two transmissions 20 s apart: %zu characters besides them\n", got.size() - 2 * msg.size());
    CHECK(got.size() <= 2 * msg.size() + 12);
  }
  // One tone gone, by a selective fade that lasts, a notch or a filter edge. Mark minus
  // space read a signal without its space tone as mark throughout and found no start bit
  // in it (86 % errors), and three engines that read it were outvoted.
  {
    std::string text;
    for (int i = 0; i < 12; ++i) text += msg + " ";
    for (int which = 0; which < 2; ++which) {
      auto x = attenuateTone(send(text, p, fs, RttyModulator::Idle::Diddle), fs, which ? p.markFreq : p.spaceFreq(), 35);
      addNoise(x, 15.0, fs, 4);
      const int ml = editDistance(trim(text), trim(decodeWith<MlDemod>(x, fs, p)));
      std::printf("%s down 35 dB, 15 dB SNR: %d errors of %zu\n", which ? "mark" : "space", ml, text.size());
      CHECK(ml <= 12);
    }
  }
  TEST_MAIN_END();
}
