// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rtty_params.h"

namespace gtty {

// Find a pair of tones, not just the strongest spectral peak. Reject ambiguous pairs.
inline bool findRttyOffset(const std::vector<float>& db, double binHz, const RttyParams& p,
                           double rangeHz, double& offset) {
  if (binHz <= 0 || rangeHz <= 0 || db.size() < 3) return false;
  const int last = static_cast<int>(db.size()) - 2;
  const int lo = std::max(1, static_cast<int>(std::ceil((p.markFreq - rangeHz) / binHz)));
  const int hi = std::min(last, static_cast<int>(std::floor((p.markFreq + rangeHz) / binHz)));
  if (lo > hi) return false;
  std::vector<float> noise;
  const int shift = static_cast<int>(std::lround((p.spaceFreq() - p.markFreq) / binHz));
  for (int k = lo; k <= hi; ++k) {
    if (k + shift < 1 || k + shift > last) continue;
    noise.push_back(db[k]);
    noise.push_back(db[k + shift]);
  }
  if (noise.empty()) return false;
  auto mid = noise.begin() + noise.size() / 2;
  std::nth_element(noise.begin(), mid, noise.end());
  const float floor = *mid;
  auto power = [&](int k) {
    double sum = 0;
    for (int j = -1; j <= 1; ++j) sum += std::pow(10.0, (db[k + j] - floor) / 10.0);
    return sum;
  };
  double best = 0, second = 0;
  int bestBin = -1;
  std::vector<double> scores(static_cast<size_t>(hi - lo + 1), 0);
  for (int k = lo; k <= hi; ++k) {
    if (k + shift < 1 || k + shift > last) continue;
    const double a = power(k), b = power(k + shift);
    if (a < 18 || b < 18 || std::min(a, b) < 0.1 * std::max(a, b)) continue;
    const double score = std::sqrt(a * b);
    scores[k - lo] = score;
    if (score > best) { best = score; bestBin = k; }
  }
  if (bestBin < 0) return false;
  for (int k = lo; k <= hi; ++k)
    if (std::abs(k - bestBin) * binHz > p.baud) second = std::max(second, scores[k - lo]);
  if (second > best * 0.7) return false;
  offset = bestBin * binHz - p.markFreq;
  return true;
}

}  // namespace gtty
