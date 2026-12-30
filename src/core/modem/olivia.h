// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Olivia and Contestia (Pawel Jalocha SP9VRC; Contestia by Nick Fedoseev UT2UZ): the
// block code under the tones.
// An Olivia block is 64 symbols and carries one 7-bit character per bit of a symbol (three
// characters with 8 tones, five with 32). A character is one of 64 Walsh functions, or its
// inverse, 64 values long: one value goes into each symbol of the block, moving up one bit
// position from symbol to symbol, after a fixed pseudo-random sequence has inverted about
// half of them. A symbol is sent as one tone, Gray coded so that the neighbouring tone is
// one bit away. The receiver undoes the steps with a soft value per bit and a fast
// Hadamard transform per character, whose peak names the character.
// Contestia is the same with blocks of 32 symbols and 6-bit characters (capitals, figures
// and punctuation only), another sequence, and so twice the speed for some 1.5 dB.
#pragma once
#include <cstdint>

namespace gtty::olivia {

constexpr int kMaxBlockSymbols = 64;
constexpr int kMaxBitsPerSymbol = 8;   // 256 tones

struct Params {
  int tones = 8;           // a power of two, 2..256
  int bandwidthHz = 250;   // 125, 250, 500, 1000 or 2000
  bool contestia = false;

  int bitsPerSymbol() const {
    int b = 0;
    while ((1 << (b + 1)) <= tones) ++b;
    return b;
  }
  int blockSymbols() const { return contestia ? 32 : 64; }
  // The tones are as far apart as there are symbols in a second.
  double baud() const { return static_cast<double>(bandwidthHz) / tones; }
  double blockSeconds() const { return blockSymbols() / baud(); }
  // The tones sit evenly either side of the centre, half a spacing inside the band edges.
  double toneHz(double centerHz, int tone) const { return centerHz + (tone - (tones - 1) / 2.0) * baud(); }
};

inline unsigned gray(unsigned binary) { return binary ^ (binary >> 1); }
inline unsigned grayInverse(unsigned g) {
  g ^= g >> 4;
  g ^= g >> 2;
  g ^= g >> 1;
  return g & 0xFFu;
}

// Contestia's 6-bit character set, as fldigi has it: capitals for small letters, a line
// feed is not sent (a carriage return is the line end), and what the set lacks goes out
// as a question mark.
uint8_t contestiaCode(uint8_t ascii);
uint8_t contestiaChar(uint8_t code);

// `bitsPerSymbol` characters (ASCII) into the symbols of a block, 64 or in Contestia 32.
// A symbol is sent on tone gray(symbol).
void encodeBlock(const uint8_t* chars, int bitsPerSymbol, uint8_t* symbols, bool contestia = false);

struct BlockResult {
  uint8_t chars[kMaxBitsPerSymbol] = {};   // ASCII
  // How far the characters' peaks stand out of the rest of their transforms: about 2.5 on
  // noise, where the "peak" is the largest of 64 random values, and tens on a clean signal.
  float score = 0;
};

// The reverse. `soft` holds a block of symbols x bitsPerSymbol values, symbol by symbol,
// positive for a 0 bit; `start` is the symbol the block begins with, the others following
// it cyclically.
void decodeBlock(const float* soft, int start, int bitsPerSymbol, BlockResult& out, bool contestia = false);

// In place, n values (a power of two): out[j] = sum of in[i] * (-1)^popcount(j & ~i).
void hadamard(float* v, int n);

}  // namespace gtty::olivia
