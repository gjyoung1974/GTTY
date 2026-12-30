// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// PSK31 / PSK63 signal generator for the modem tests: Varicode, cosine-shaped phase reversals.
#pragma once
#include <cmath>
#include <string>
#include <vector>

#include "core/modem/varicode.h"

namespace gtty {

// Unit-amplitude BPSK at `carrierHz` and `baud`: `preamble` reversals, the text, a steady
// carrier as postamble, with 0.3 s of silence before and after.
inline std::vector<float> modulatePsk(const std::string& text, double carrierHz, double fs, int preamble = 32,
                                      double baud = 31.25) {
  std::vector<int> bits(preamble, 0);
  for (unsigned char c : text) {
    const uint16_t code = varicode::encode(c);
    for (int i = varicode::length(code) - 1; i >= 0; --i) bits.push_back((code >> i) & 1);
    bits.push_back(0);
    bits.push_back(0);
  }
  bits.insert(bits.end(), 32, 1);
  const double spb = fs / baud;
  std::vector<float> out(static_cast<size_t>(fs * 0.3), 0.f);
  const size_t total = static_cast<size_t>(bits.size() * spb);
  double sign = 1.0;
  size_t bitIdx = 0;
  for (size_t n = 0; n < total; ++n) {
    const size_t k = std::min(bits.size() - 1, static_cast<size_t>(n / spb));
    if (k != bitIdx) {
      if (bits[bitIdx] == 0) sign = -sign;
      bitIdx = k;
    }
    const double frac = n / spb - static_cast<double>(k);
    const double amp = bits[k] == 0 ? sign * std::cos(M_PI * frac) : sign;
    out.push_back(static_cast<float>(amp * std::cos(2.0 * M_PI * carrierHz * n / fs)));
  }
  out.insert(out.end(), static_cast<size_t>(fs * 0.3), 0.f);
  return out;
}

inline std::vector<float> modulatePsk31(const std::string& text, double carrierHz, double fs, int preamble = 32) {
  return modulatePsk(text, carrierHz, fs, preamble, 31.25);
}
inline std::vector<float> modulatePsk63(const std::string& text, double carrierHz, double fs, int preamble = 32) {
  return modulatePsk(text, carrierHz, fs, preamble, 62.5);
}

}  // namespace gtty
