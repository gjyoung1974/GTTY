// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace gtty {

// Exact boxcar or periodic Hann convolution, using three sliding Fourier bins.
class SlidingWindow {
 public:
  void configure(size_t length, bool hann) {
    length_ = length;
    hann_ = hann;
    delay_.assign(length, {});
    pos_ = 0;
    sums_[0] = sums_[1] = sums_[2] = {};
    const double angle = 2.0 * M_PI / length;
    rotation_ = std::polar(1.0, angle);
    halfPhase_ = std::polar(1.0, angle / 2.0);
  }

  std::complex<float> process(std::complex<float> input) {
    const std::complex<double> x = input;
    const std::complex<double> delta = x - delay_[pos_];
    delay_[pos_] = x;
    if (++pos_ == length_) pos_ = 0;
    sums_[0] += delta;
    if (!hann_) return static_cast<std::complex<float>>(sums_[0] * (2.0 / length_));
    sums_[1] = rotation_ * sums_[1] + delta;
    sums_[2] = std::conj(rotation_) * sums_[2] + delta;
    const auto weighted = 0.5 * sums_[0] -
        0.25 * (halfPhase_ * sums_[1] + std::conj(halfPhase_) * sums_[2]);
    return static_cast<std::complex<float>>(weighted * (4.0 / length_));
  }

  void reset() {
    std::fill(delay_.begin(), delay_.end(), std::complex<double>{});
    sums_[0] = sums_[1] = sums_[2] = {};
    pos_ = 0;
  }

 private:
  size_t length_ = 0, pos_ = 0;
  bool hann_ = false;
  std::vector<std::complex<double>> delay_;
  std::complex<double> sums_[3]{}, rotation_{}, halfPhase_{};
};

}  // namespace gtty
