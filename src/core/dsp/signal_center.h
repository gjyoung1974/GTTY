// Where a narrow signal sits in a power spectrum: for tuning to a PSK31 signal that was
// clicked near. The strongest bin will not do: an idling PSK31 signal is two lines 31 Hz
// apart with nothing between them, and its carrier is the middle of the two.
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
// 3 dB above it counts.
inline double signalCenterNear(const std::vector<float>& power, double binHz, double hz, float noiseFloor) {
  const float floor = 2.f * noiseFloor;
  double c = spectralCentroid(power, binHz, hz, 40.0, floor);
  for (int i = 0; i < 3; ++i) c = spectralCentroid(power, binHz, c, 25.0, floor);
  return c;
}

}  // namespace gtty
