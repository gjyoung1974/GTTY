#include "core/modem/olivia.h"

#include <cmath>

namespace gtty::olivia {

namespace {
// Bit n says whether the n-th value of a character is inverted; each character of a block
// starts 13 places further on.
constexpr uint64_t kScramble = 0xE257E6D0291574ECull;
constexpr int kScrambleStep = 13;

inline bool scrambled(int ch, int t) { return (kScramble >> ((t + kScrambleStep * ch) & 63)) & 1u; }
inline bool oddParity(unsigned v) { return __builtin_parity(v); }
}  // namespace

void encodeBlock(const uint8_t* chars, int bitsPerSymbol, uint8_t symbols[kBlockSymbols]) {
  for (int t = 0; t < kBlockSymbols; ++t) symbols[t] = 0;
  for (int ch = 0; ch < bitsPerSymbol; ++ch) {
    const unsigned c = chars[ch] & 127u;
    const unsigned walsh = c & 63u;
    const bool inverse = c >= 64;
    for (int t = 0; t < kBlockSymbols; ++t) {
      // Value t of Walsh function `walsh` is -1 where an odd number of its bits are not in t.
      bool minus = oddParity(walsh & ~static_cast<unsigned>(t) & 63u) != inverse;
      if (scrambled(ch, t)) minus = !minus;
      if (minus) symbols[t] |= static_cast<uint8_t>(1u << ((ch + t) % bitsPerSymbol));
    }
  }
}

void hadamard64(float* v) {
  for (int step = 1; step < kBlockSymbols; step *= 2)
    for (int base = 0; base < kBlockSymbols; base += 2 * step)
      for (int k = base; k < base + step; ++k) {
        const float a = v[k], b = v[k + step];
        v[k] = a + b;
        v[k + step] = b - a;
      }
}

void decodeBlock(const float* soft, int start, int bitsPerSymbol, BlockResult& out) {
  float peaks = 0, rest = 0;
  for (int ch = 0; ch < bitsPerSymbol; ++ch) {
    float v[kBlockSymbols];
    for (int t = 0; t < kBlockSymbols; ++t) {
      const float s = soft[((start + t) & 63) * bitsPerSymbol + (ch + t) % bitsPerSymbol];
      v[t] = scrambled(ch, t) ? -s : s;
    }
    hadamard64(v);
    int best = 0;
    float bestMag = -1, energy = 0;
    for (int j = 0; j < kBlockSymbols; ++j) {
      const float m = std::fabs(v[j]);
      energy += m * m;
      if (m > bestMag) { bestMag = m; best = j; }
    }
    out.chars[ch] = static_cast<uint8_t>(v[best] < 0 ? best + 64 : best);
    peaks += bestMag;
    rest += energy - bestMag * bestMag;
  }
  const float rms = std::sqrt(rest / (bitsPerSymbol * (kBlockSymbols - 1)));
  out.score = rms > 0 ? peaks / (bitsPerSymbol * rms) : 0.f;
}

}  // namespace gtty::olivia
