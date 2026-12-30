// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace gtty {

// Delayed normalized LMS predictor: its residual suppresses predictable carriers.
class AdaptiveNotch {
 public:
  float process(float sample) {
    history_[pos_] = sample;
    float prediction = 0, energy = 1e-6f;
    for (size_t i = 0; i < weights_.size(); ++i) {
      const float x = history_[(pos_ + history_.size() - kDelay - i) % history_.size()];
      prediction += weights_[i] * x;
      energy += x * x;
    }
    const float error = sample - prediction;
    // Slower adaptation preserves the wanted signal in the RTTY interference test.
    const float gain = 0.02f * error / energy;
    for (size_t i = 0; i < weights_.size(); ++i) {
      const float x = history_[(pos_ + history_.size() - kDelay - i) % history_.size()];
      weights_[i] = 0.99999f * weights_[i] + gain * x;
    }
    if (++pos_ == history_.size()) pos_ = 0;
    return error;
  }

  void reset() {
    history_.fill(0);
    weights_.fill(0);
    pos_ = 0;
  }

 private:
  static constexpr size_t kDelay = 48;
  std::array<float, 96> history_{};
  std::array<float, 48> weights_{};
  size_t pos_ = 0;
};

}  // namespace gtty
