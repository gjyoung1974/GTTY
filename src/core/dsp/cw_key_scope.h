// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The tuning scope's own circuit in CW: the keying of the tone the decoder is tuned to,
// for the eye. The audio is mixed down from that tone and filtered to the width of fast
// keying, and the size of what is left is given every 5 ms as how far it stands over the
// noise: 0 at the noise, 1 at kSpanDb over it. The noise is the level the signal is at or
// under a tenth of the time, which the gaps of keying are and its marks are not.
// A picture only: the decoder (CwDemod) has its own filters and decides by them.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

#include "core/modem/rtty_demodulator.h"   // ScopePoint

namespace gtty {

class CwKeyScope {
 public:
  static constexpr double kPointSec = 0.005;   // a point every 5 ms
  static constexpr double kSpanDb = 34.0;      // full height over the noise
  static constexpr double kFloorDb = 10.0;     // the noise itself reaches this far over its low level: not drawn

  void configure(double sampleRate, double toneHz) {
    const double fs = sampleRate > 0 ? sampleRate : 12000.0;
    const bool same = fs == fs_ && every_ > 0 && configured_;
    fs_ = fs;
    setTone(toneHz);
    if (same) return;   // retuned: what it knows of the noise holds
    configured_ = true;
    // Two poles at 45 Hz: a dit at 50 WPM (24 ms) still reaches full height.
    alpha_ = 1.0 - std::exp(-2.0 * M_PI * 45.0 / fs_);
    every_ = std::max<size_t>(1, static_cast<size_t>(fs_ * kPointSec + 0.5));
    reset();
  }
  // The tone may move as AFC follows the station: the phase carries on.
  void setTone(double hz) { step_ = std::polar(1.0, -2.0 * M_PI * hz / fs_); }
  void reset() {
    osc_ = {1.0, 0.0};
    s1_ = s2_ = {0.0, 0.0};
    count_ = 0;
    floor_ = 0;
    pts_.clear();
  }

  void process(const float* in, size_t n) {
    for (size_t i = 0; i < n; ++i) {
      osc_ *= step_;
      s1_ += alpha_ * (static_cast<double>(in[i]) * osc_ - s1_);
      s2_ += alpha_ * (s1_ - s2_);
      if (++count_ < every_) continue;
      count_ = 0;
      osc_ /= std::abs(osc_);   // the rounding of many small turns
      const double env = std::abs(s2_) + 1e-9;
      // Down fast, up slowly: it settles where the signal is under it a tenth of the time.
      if (floor_ <= 0) floor_ = env;
      floor_ *= env < floor_ ? 0.982 : 1.002;
      const double db = 20.0 * std::log10(env / floor_);
      pts_.push_back({0.f, static_cast<float>(std::clamp((db - kFloorDb) / (kSpanDb - kFloorDb), 0.0, 1.0))});
    }
  }
  void take(std::vector<ScopePoint>& out) {
    out.clear();
    out.swap(pts_);
  }

 private:
  double fs_ = 12000.0, alpha_ = 0.02;
  std::complex<double> step_{1.0, 0.0}, osc_{1.0, 0.0}, s1_, s2_;
  size_t every_ = 60, count_ = 0;
  bool configured_ = false;
  double floor_ = 0;
  std::vector<ScopePoint> pts_;
};

}  // namespace gtty
