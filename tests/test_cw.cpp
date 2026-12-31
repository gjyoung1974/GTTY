// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Morse timing, the keyed tone generator and the tuning scope's keying trace.
#include <cmath>
#include <vector>

#include "core/dsp/cw_key_scope.h"
#include "core/dsp/signal_center.h"
#include "core/modem/cw.h"
#include "check.h"

using namespace gtty;

int main() {
  const double dit = 1.2 / 20;
  auto e = morseElements("E", 20);
  CHECK_EQ(e.size(), size_t(1));
  CHECK(e[0].on);
  CHECK(std::fabs(e[0].seconds - dit) < 1e-9);

  // "PARIS" is 50 units including the trailing word gap; without it, 43.
  auto p = morseElements("PARIS", 20);
  CHECK(std::fabs(cwDuration(p) - 43 * dit) < 1e-9);
  auto pw = morseElements("PARIS ", 20);
  CHECK(std::fabs(cwDuration(pw) - 50 * dit) < 1e-9);

  // Inter-character gap is 3 units: "EE" = dit + 3 + dit.
  auto ee = morseElements("EE", 20);
  CHECK_EQ(ee.size(), size_t(3));
  CHECK(!ee[1].on);
  CHECK(std::fabs(ee[1].seconds - 3 * dit) < 1e-9);
  // Word gap is 7 units and swallows the character gap.
  auto ewe = morseElements("E E", 20);
  CHECK_EQ(ewe.size(), size_t(3));
  CHECK(std::fabs(ewe[1].seconds - 7 * dit) < 1e-9);
  // Unknown characters are skipped; slash is known.
  CHECK_EQ(morseElements("#", 20).size(), size_t(0));
  CHECK_EQ(morseElements("/", 20).size(), size_t(9));

  // Tone generator: energy while keyed, silence after, finished flag.
  CwTone t;
  t.prepare(morseElements("T", 20), 8000, 1000, 0.5f);
  CHECK(!t.finished());
  std::vector<float> buf(8000);
  t.generate(buf.data(), buf.size());   // 1 s; the dah lasts 180 ms
  double on = 0, off = 0;
  for (size_t i = 100; i < 1300; ++i) on += buf[i] * buf[i];
  for (size_t i = 4000; i < 8000; ++i) off += buf[i] * buf[i];
  CHECK(on > 100);
  CHECK(off < 1e-6);
  CHECK(t.finished());

  // The scope's trace: up in the marks and down in the gaps of a station in noise, on its
  // tone and not beside it, and nothing much on noise alone.
  {
    const auto el = morseElements("PARIS PARIS PARIS", 25);
    const size_t lead = 12000, n = lead + static_cast<size_t>(cwDuration(el) * 12000);
    std::vector<float> a(n, 0.f), noise(n);
    CwTone tone;
    tone.prepare(el, 12000, 700, 0.2f);
    tone.generate(a.data() + lead, n - lead);
    unsigned s = 4711;
    for (size_t i = 0; i < n; ++i) {
      float g = 0;
      for (int k = 0; k < 12; ++k) { s = s * 1664525u + 1013904223u; g += static_cast<float>(s >> 8) / 16777216.f; }
      noise[i] = 0.05f * (g - 6);
      a[i] += noise[i];
    }
    auto trace = [&](const std::vector<float>& x, double hz) {
      CwKeyScope ks;
      ks.configure(12000, hz);
      ks.process(x.data(), x.size());
      std::vector<ScopePoint> pts;
      ks.take(pts);
      return pts;
    };
    const auto pts = trace(a, 700);
    CHECK_EQ(pts.size(), n / 60);
    // Against the key as it was sent, a point every 5 ms, away from the edges.
    double up = 0, down = 0;
    int ups = 0, downs = 0;
    double at = static_cast<double>(lead) / 12000.0;
    for (const auto& e : el) {
      for (double tt = at + 0.02; tt < at + e.seconds - 0.012; tt += 0.005) {
        const size_t i = static_cast<size_t>(tt / 0.005);
        if (i >= pts.size()) break;
        (e.on ? up : down) += pts[i].y;
        ++(e.on ? ups : downs);
      }
      at += e.seconds;
    }
    CHECK(ups > 50 && downs > 50);
    CHECK(up / ups > 0.6);
    CHECK(down / downs < 0.15);
    double beside = 0, quiet = 0;
    const auto off = trace(a, 1000), none = trace(noise, 700);
    for (const auto& q : off) beside += q.y;
    for (const auto& q : none) quiet += q.y;
    CHECK(beside / off.size() < 0.1);
    CHECK(quiet / none.size() < 0.1);
  }
  // Zero beat: the strongest station near the cursor, by the centre of its line; none in noise.
  {
    const double binHz = 2.0;
    std::vector<float> pw(2000, 1.f);                    // noise at 1 a bin
    pw[440] = 60; pw[441] = 200; pw[442] = 60;           // a station at 882 Hz
    pw[300] = 30;                                        // a weaker one at 600 Hz
    pw[600] = 5000;                                      // a strong one at 1200 Hz, out of reach
    CHECK(std::fabs(strongestSignalNear(pw, binHz, 700.0, 300.0, 1.f) - 882.0) < 1.0);
    CHECK(std::fabs(strongestSignalNear(pw, binHz, 500.0, 150.0, 1.f) - 600.0) < 1.0);
    CHECK(strongestSignalNear(pw, binHz, 2500.0, 300.0, 1.f) < 0);
    CHECK(strongestSignalNear({}, binHz, 700.0, 300.0, 1.f) < 0);
  }
  TEST_MAIN_END();
}
