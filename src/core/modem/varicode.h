// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// PSK31 Varicode (G3PLX): a variable-length code for the 128 ASCII characters. No code
// contains two zeros in a row, so "00" between characters marks where one ends.
#pragma once
#include <cstdint>

namespace gtty::varicode {

// The code of an ASCII character, most significant bit first, without the "00" that
// follows it on the air. 0 for characters outside ASCII.
uint16_t encode(unsigned char c);
// Number of bits in a code (1..10).
int length(uint16_t code);
// The character with this code, or -1 when there is none.
int decode(uint32_t code);

}  // namespace gtty::varicode
