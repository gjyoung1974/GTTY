// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/psk_modulator.h"

#include <algorithm>
#include <cmath>

#include "core/modem/varicode.h"

namespace gtty {

PskModulator::PskModulator(double sampleRate) : fs_(sampleRate) {}

int PskModulator::nextBit() {
  if (preambleLeft_ > 0) {
    --preambleLeft_;
    return 0;
  }
  if (heldBit_ >= 0) {
    const int b = heldBit_;
    heldBit_ = -1;
    return b;
  }
  if (bitsLeft_ > 0) return static_cast<int>((bits_ >> --bitsLeft_) & 1u);
  uint8_t c;
  if (queue_.pop(&c, 1) == 1) {
    if (c == kCarrier) { sendingChar_.store(false); return qpskNow_ ? 0 : kHold; }
    sendingChar_.store(true);
    const uint16_t code = varicode::encode(c);
    bits_ = static_cast<uint32_t>(code) << 2;   // the code, then "00"
    bitsLeft_ = varicode::length(code) + 2;
    sent_.push(&c, 1);
    return static_cast<int>((bits_ >> --bitsLeft_) & 1u);
  }
  sendingChar_.store(false);
  switch (static_cast<Idle>(idle_.load())) {
    case Idle::Keepalive: return 0;
    case Idle::Carrier: return kHold;
    default: return -1;
  }
}

void PskModulator::nextSymbol() {
  // What the symbol just ended leaves behind.
  if (shape_ == Shape::Symbol) from_ = to_;
  else if (shape_ == Shape::RampUp) on_ = true;
  else if (shape_ == Shape::RampDown) on_ = false;

  const double spb = fs_.load() / baud_.load();
  if (!on_) {   // between transmissions: the mode may have changed
    qpskNow_ = qpsk_.load();
    reverseNow_ = reverse_.load();
    encoder_ = 0;
  }
  const int bit = nextBit();
  if (bit < 0) {
    shape_ = on_ ? Shape::RampDown : Shape::Off;
  } else if (!on_) {
    shape_ = Shape::RampUp;   // bring the carrier up over one symbol; then the preamble, then the bit
    heldBit_ = bit;
    preambleLeft_ = preamble_.load();
    to_ = from_;
  } else {
    shape_ = Shape::Symbol;
    // Quarter turns the phase moves on by: a 0 is a reversal, a 1 none. In QPSK the two
    // bits the encoder gives for the bit decide, as fldigi has them: 0 a half turn, 1
    // three quarters, 2 none, 3 a quarter, counted the other way round on the upper sideband.
    int quarters = bit ? 0 : 2;
    if (qpskNow_ && bit != kHold) {
      encoder_ = ((encoder_ << 1) | static_cast<unsigned>(bit)) & 0x1Fu;
      unsigned sym = static_cast<unsigned>(__builtin_parity(encoder_ & 0x17u)) | (static_cast<unsigned>(__builtin_parity(encoder_ & 0x19u)) << 1);
      if (!reverseNow_) sym = (4 - sym) & 3;
      quarters = static_cast<int>((sym + 2) & 3);
    }
    static const std::complex<double> turn[4] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    to_ = from_ * turn[quarters];
  }
  // Silence is looked at again every few milliseconds, so a transmission starts promptly.
  symLen_ = shape_ == Shape::Off ? std::min(spb, 64.0) : spb;
  symRemain_ += symLen_;
  busy_.store(shape_ != Shape::Off);
}

void PskModulator::generate(float* out, size_t n) {
  if (restart_.exchange(false)) {
    shape_ = Shape::Off;
    on_ = false;
    from_ = to_ = {1.0, 0.0};
    symRemain_ = 0;
    bitsLeft_ = 0;
    heldBit_ = -1;
    preambleLeft_ = 0;
  }
  const double inc = 2.0 * M_PI * carrier_.load() / fs_.load();
  const float amp = amplitude_.load();
  for (size_t i = 0; i < n; ++i) {
    if (symRemain_ <= 0) nextSymbol();
    const double frac = std::clamp(1.0 - symRemain_ / symLen_, 0.0, 1.0);
    std::complex<double> a{};
    switch (shape_) {
      case Shape::Off: break;
      case Shape::Symbol: {   // a reversal goes through zero, a quarter turn cuts the corner
        const double k = 0.5 - 0.5 * std::cos(M_PI * frac);
        a = from_ * (1.0 - k) + to_ * k;
        break;
      }
      case Shape::RampUp: a = from_ * std::sin(0.5 * M_PI * frac); break;
      case Shape::RampDown: a = from_ * std::cos(0.5 * M_PI * frac); break;
    }
    // The quarter turns are fldigi's, which sends I on the cosine and Q on the sine.
    out[i] = static_cast<float>(amp * (a.real() * std::cos(phase_) + a.imag() * std::sin(phase_)));
    phase_ += inc;
    if (phase_ > 2.0 * M_PI) phase_ -= 2.0 * M_PI;
    symRemain_ -= 1.0;
  }
}

}  // namespace gtty
