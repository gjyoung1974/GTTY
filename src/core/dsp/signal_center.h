// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Where a narrow signal sits in a power spectrum: for tuning to a PSK signal that was
// clicked near. The strongest bin will not do: an idling PSK signal is two lines one
// symbol rate apart (31 Hz in PSK31) with nothing between them, and its carrier is the
// middle of the two.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace gtty {

// Centre of the power above `floor` within halfSpanHz of centerHz; centerHz itself when
// nothing there rises above the floor. `power` is linear power per bin.
inline double spectralCentroid(const std::vector<float>& power, double binHz, double centerHz, double halfSpanHz,
                               float floor) {
  if (power.empty() || binHz <= 0) return centerHz;
  const long last = static_cast<long>(power.size()) - 1;
  const long k0 = std::clamp(static_cast<long>(std::ceil((centerHz - halfSpanHz) / binHz)), 0L, last);
  const long k1 = std::clamp(static_cast<long>(std::floor((centerHz + halfSpanHz) / binHz)), 0L, last);
  double sum = 0, moment = 0;
  for (long k = k0; k <= k1; ++k) {
    const double w = std::max(0.0, static_cast<double>(power[k]) - floor);
    sum += w;
    moment += w * k * binHz;
  }
  return sum > 0 ? moment / sum : centerHz;
}

// The centre of the signal nearest `hz`: a wide look to find it, then narrower ones that
// leave its neighbours out. `noiseFloor` is the noise power per bin; only what stands
// 3 dB above it counts. `widthHz` is how wide the signal is: its symbol rate.
inline double signalCenterNear(const std::vector<float>& power, double binHz, double hz, float noiseFloor,
                               double widthHz = 31.25) {
  const float floor = 2.f * noiseFloor;
  double c = spectralCentroid(power, binHz, hz, 1.28 * widthHz, floor);
  for (int i = 0; i < 3; ++i) c = spectralCentroid(power, binHz, c, 0.8 * widthHz, floor);
  return c;
}

// The strongest narrow signal within halfSpanHz of `hz` (CW, for zero beat): the centre of
// the power about its highest bin. Negative when nothing there stands 6 dB over the noise.
inline double strongestSignalNear(const std::vector<float>& power, double binHz, double hz, double halfSpanHz,
                                  float noiseFloor) {
  if (power.empty() || binHz <= 0) return -1.0;
  const long last = static_cast<long>(power.size()) - 1;
  const long k0 = std::clamp(static_cast<long>(std::ceil((hz - halfSpanHz) / binHz)), 0L, last);
  const long k1 = std::clamp(static_cast<long>(std::floor((hz + halfSpanHz) / binHz)), 0L, last);
  long best = k0;
  for (long k = k0; k <= k1; ++k) if (power[k] > power[best]) best = k;
  if (power[best] < 4.f * noiseFloor) return -1.0;
  // A keyed tone is a few bins wide: its skirts down to half its height, not the neighbours.
  return spectralCentroid(power, binHz, best * binHz, std::max(2 * binHz, 12.0), 0.5f * power[best]);
}

// The middle of a band of tones `widthHz` wide (Olivia, Contestia) near `hz`: where a
// window of that width holds the most power, looked for half a width either side of `hz`.
// `hz` itself when what is there does not stand 3 dB over the noise, taken over the band.
inline double bandCenterNear(const std::vector<float>& power, double binHz, double hz, float noiseFloor, double widthHz) {
  const long bins = static_cast<long>(power.size()), n = std::lround(widthHz / binHz);
  if (binHz <= 0 || n < 2 || bins < n + 2) return hz;
  std::vector<double> sum(bins + 1, 0.0);
  for (long k = 0; k < bins; ++k) sum[k + 1] = sum[k] + power[k];
  // Windows by their first bin: the centre of window k0 is (k0 + (n - 1) / 2) bins up.
  const double first = hz / binHz - (n - 1) / 2.0;
  const long lo = std::clamp(static_cast<long>(std::floor(first - n / 2.0)), 0L, bins - n);
  const long hi = std::clamp(static_cast<long>(std::ceil(first + n / 2.0)), 0L, bins - n);
  double best = 0;
  for (long k = lo; k <= hi; ++k) best = std::max(best, sum[k + n] - sum[k]);
  if (best < 2.0 * noiseFloor * n) return hz;
  // The band is a little narrower than the window, so the best is a plateau: its middle.
  double weight = 0, moment = 0;
  for (long k = lo; k <= hi; ++k) {
    const double w = std::max(0.0, sum[k + n] - sum[k] - 0.95 * best);
    weight += w;
    moment += w * (k + (n - 1) / 2.0) * binHz;
  }
  return weight > 0 ? moment / weight : hz;
}

}  // namespace gtty
