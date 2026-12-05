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
    if (c == kCarrier) { sendingChar_.store(false); return 1; }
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
    case Idle::Carrier: return 1;
    default: return -1;
  }
}

void PskModulator::nextSymbol() {
  // What the symbol just ended leaves behind.
  if (shape_ == Shape::Reverse) sign_ = -sign_;
  else if (shape_ == Shape::RampUp) on_ = true;
  else if (shape_ == Shape::RampDown) on_ = false;

  const double spb = fs_.load() / baud_.load();
  const int bit = nextBit();
  if (bit < 0) {
    shape_ = on_ ? Shape::RampDown : Shape::Off;
  } else if (!on_) {
    shape_ = Shape::RampUp;   // bring the carrier up over one symbol; then the preamble, then the bit
    heldBit_ = bit;
    preambleLeft_ = preamble_.load();
  } else {
    shape_ = bit ? Shape::Hold : Shape::Reverse;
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
    sign_ = 1.0;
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
    double a = 0;
    switch (shape_) {
      case Shape::Off: break;
      case Shape::Hold: a = sign_; break;
      case Shape::Reverse: a = sign_ * std::cos(M_PI * frac); break;
      case Shape::RampUp: a = sign_ * std::sin(0.5 * M_PI * frac); break;
      case Shape::RampDown: a = sign_ * std::cos(0.5 * M_PI * frac); break;
    }
    out[i] = static_cast<float>(amp * a * std::cos(phase_));
    phase_ += inc;
    if (phase_ > 2.0 * M_PI) phase_ -= 2.0 * M_PI;
    symRemain_ -= 1.0;
  }
}

}  // namespace gtty
