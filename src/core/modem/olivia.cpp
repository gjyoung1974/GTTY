// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/olivia.h"

#include <cmath>

namespace gtty::olivia {

namespace {
// Bit n says whether the n-th value of a character is inverted; each character of a block
// starts 13 places further on, in Contestia 5.
constexpr uint64_t kScrambleOlivia = 0xE257E6D0291574ECull;
constexpr uint64_t kScrambleContestia = 0xEDB88320ull;

struct Code {
  int n;              // symbols in a block
  uint64_t scramble;
  int step;
  bool scrambled(int ch, int t) const { return (scramble >> ((t + step * ch) & (n - 1))) & 1u; }
};
inline Code codeFor(bool contestia) { return contestia ? Code{32, kScrambleContestia, 5} : Code{64, kScrambleOlivia, 13}; }
inline bool oddParity(unsigned v) { return __builtin_parity(v); }
}  // namespace

uint8_t contestiaCode(uint8_t c) {
  if (c >= 'a' && c <= 'z') c = static_cast<uint8_t>(c - 'a' + 'A');
  if (c == ' ') return 59;
  if (c == '\r') return 60;
  if (c == '\n') return 0;
  if (c >= 33 && c <= 90) return static_cast<uint8_t>(c - 32);
  if (c == 8) return 61;
  if (c == 0) return 0;
  return '?' - 32;
}

uint8_t contestiaChar(uint8_t code) {
  if (code == 0) return 0;
  if (code == 59) return ' ';
  if (code == 60) return '\r';
  if (code == 61) return 8;
  return static_cast<uint8_t>(code + 32);
}

void encodeBlock(const uint8_t* chars, int bitsPerSymbol, uint8_t* symbols, bool contestia) {
  const Code code = codeFor(contestia);
  const unsigned mask = static_cast<unsigned>(code.n - 1);
  for (int t = 0; t < code.n; ++t) symbols[t] = 0;
  for (int ch = 0; ch < bitsPerSymbol; ++ch) {
    const unsigned c = contestia ? contestiaCode(chars[ch]) : chars[ch] & 127u;
    const unsigned walsh = c & mask;
    const bool inverse = c >= static_cast<unsigned>(code.n);
    for (int t = 0; t < code.n; ++t) {
      // Value t of Walsh function `walsh` is -1 where an odd number of its bits are not in t.
      bool minus = oddParity(walsh & ~static_cast<unsigned>(t) & mask) != inverse;
      if (code.scrambled(ch, t)) minus = !minus;
      if (minus) symbols[t] |= static_cast<uint8_t>(1u << ((ch + t) % bitsPerSymbol));
    }
  }
}

void hadamard(float* v, int n) {
  for (int step = 1; step < n; step *= 2)
    for (int base = 0; base < n; base += 2 * step)
      for (int k = base; k < base + step; ++k) {
        const float a = v[k], b = v[k + step];
        v[k] = a + b;
        v[k + step] = b - a;
      }
}

void decodeBlock(const float* soft, int start, int bitsPerSymbol, BlockResult& out, bool contestia) {
  const Code code = codeFor(contestia);
  const int n = code.n;
  float peaks = 0, rest = 0;
  for (int ch = 0; ch < bitsPerSymbol; ++ch) {
    float v[kMaxBlockSymbols];
    for (int t = 0; t < n; ++t) {
      const float s = soft[((start + t) & (n - 1)) * bitsPerSymbol + (ch + t) % bitsPerSymbol];
      v[t] = code.scrambled(ch, t) ? -s : s;
    }
    hadamard(v, n);
    int best = 0;
    float bestMag = -1, energy = 0;
    for (int j = 0; j < n; ++j) {
      const float m = std::fabs(v[j]);
      energy += m * m;
      if (m > bestMag) { bestMag = m; best = j; }
    }
    const uint8_t c = static_cast<uint8_t>(v[best] < 0 ? best + n : best);
    out.chars[ch] = contestia ? contestiaChar(c) : c;
    peaks += bestMag;
    rest += energy - bestMag * bestMag;
  }
  const float rms = std::sqrt(rest / (bitsPerSymbol * (n - 1)));
  out.score = rms > 0 ? peaks / (bitsPerSymbol * rms) : 0.f;
}

}  // namespace gtty::olivia
