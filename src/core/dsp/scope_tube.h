// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The signals for an oscilloscope tuning display, as a terminal unit of tuned circuits
// gives them: the audio through a resonator on the mark tone drives X, through one on the
// space tone drives Y. The resonators are broad next to the decoders' matched filters, so
// each tone leaks into the other one's circuit a quarter turn late, and that is what
// opens the two lines into ellipses ("crossed bananas"). A signal off frequency falls on
// the slope of both circuits: its ellipses shrink, turn and open up.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

#include "core/modem/rtty_demodulator.h"   // ScopePoint

namespace gtty {

class ScopeTube {
 public:
  void configure(double sampleRate, double markHz, double spaceHz, double baud) {
    fs_ = sampleRate;
    markHz_ = markHz;
    spaceHz_ = spaceHz;
    // Broad enough to follow the keying and to leak about a quarter of the other tone,
    // whatever the shift.
    const double halfWidthHz = std::max(0.28 * std::fabs(spaceHz - markHz), 0.75 * baud);
    alpha_ = static_cast<float>(1.0 - std::exp(-2.0 * M_PI * halfWidthHz / fs_));
    levelDecay_ = static_cast<float>(std::exp(-1.0 / (0.6 * fs_)));
    setOffset(offsetHz_);
  }
  // Where AFC has the decoder: the circuits follow it, so the display shows what is decoded.
  void setOffset(double hz) {
    offsetHz_ = hz;
    mark_.inc = 2.0 * M_PI * (markHz_ + hz) / fs_;
    space_.inc = 2.0 * M_PI * (spaceHz_ + hz) / fs_;
  }
  void process(const float* in, size_t n) {
    for (size_t i = 0; i < n; ++i) {
      const cf m0 = mark_.z, s0 = space_.z;
      const double pm = mark_.phase, ps = space_.phase;
      run(mark_, in[i]);
      run(space_, in[i]);
      level_ = std::max({std::abs(mark_.z), std::abs(space_.z), level_ * levelDecay_, 1e-5f});
      if (pts_.size() + kSub > kMaxPoints) continue;
      // The beam between two samples: the circuits' outputs change slowly, the tones
      // they ring at do not, so the tone is turned on in steps and the output drawn through.
      const float g = 1.f / level_;
      for (int k = 1; k <= kSub; ++k) {
        const float t = static_cast<float>(k) / kSub;
        const cf m = m0 + (mark_.z - m0) * t, s = s0 + (space_.z - s0) * t;
        const double am = pm + mark_.inc * t, as = ps + space_.inc * t;
        pts_.push_back({g * (m.real() * static_cast<float>(std::cos(am)) - m.imag() * static_cast<float>(std::sin(am))),
                        g * (s.real() * static_cast<float>(std::cos(as)) - s.imag() * static_cast<float>(std::sin(as)))});
      }
    }
  }
  void take(std::vector<ScopePoint>& out) {
    out.insert(out.end(), pts_.begin(), pts_.end());
    pts_.clear();
  }
  // Points for each second of audio.
  double pointRate() const { return fs_ * kSub; }

 private:
  using cf = std::complex<float>;
  struct Circuit {
    double phase = 0, inc = 0;
    cf z{};
  };
  void run(Circuit& c, float x) {
    // A resonator as a one-pole low-pass on the signal mixed down from its tone.
    const cf lo(static_cast<float>(std::cos(c.phase)), static_cast<float>(-std::sin(c.phase)));
    c.z += alpha_ * (2.f * x * lo - c.z);
    c.phase += c.inc;
    if (c.phase > 2.0 * M_PI) c.phase -= 2.0 * M_PI;
  }
  static constexpr int kSub = 4;
  static constexpr size_t kMaxPoints = 16384;
  double fs_ = 12000, markHz_ = 2125, spaceHz_ = 2295, offsetHz_ = 0;
  float alpha_ = 0.03f, levelDecay_ = 0.9999f, level_ = 1e-5f;
  Circuit mark_, space_;
  std::vector<ScopePoint> pts_;
};

}  // namespace gtty
