// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// PSK31 / PSK63 modulator: queues ASCII characters and generates BPSK or QPSK at 31.25 or
// 62.5 baud, each symbol fading into the next along a cosine so the signal stays as wide
// as its symbol rate. In BPSK a reversal is a 0 and no reversal a 1; characters go out in
// Varicode with "00" between them. In QPSK those bits go through a convolutional encoder
// first, whose two bits a symbol turn the phase by none, a quarter, a half or three
// quarters of a turn (see PskDemod).
// queueChar() may be called from one thread while generate() runs in the audio thread
// (lock-free).
#pragma once
#include <atomic>
#include <complex>
#include <cstddef>
#include <cstdint>

#include "core/modem/text_modulator.h"
#include "core/ring_buffer.h"

namespace gtty {

class PskModulator : public TextModulator {
 public:
  // Idle::Silence ramps the carrier down; Idle::Keepalive sends reversals.

  explicit PskModulator(double sampleRate = 48000.0);

  void setSampleRate(double fs) override { fs_.store(fs); }
  void setCarrier(double hz) override { carrier_.store(hz); }
  // Symbol rate; takes effect at the next symbol, so set it between transmissions.
  void setBaud(double baud) { baud_.store(baud); }
  double baud() const { return baud_.load(); }
  // QPSK, and the sideband the transmitter is on (the quarter turns go the other way
  // round on the lower). Taken when the carrier comes up: set them between transmissions.
  void setQpsk(bool on) { qpsk_.store(on); }
  void setReverse(bool on) { reverse_.store(on); }
  void setAmplitude(float a) override { amplitude_.store(a); }
  void setIdleMode(Idle m) override { idle_.store(static_cast<int>(m)); }
  // Phase reversals sent each time the carrier comes up from silence, before anything
  // queued: the far end needs them to find the symbol timing.
  void setPreamble(int symbols) { preamble_.store(symbols); }

  // Producer side.
  bool queueChar(unsigned char c) override { return c < 128 && push(c); }
  // n symbols that end a transmission (a postamble): steady carrier in BPSK, which closes
  // the far end's squelch; in QPSK reversals, which carry the last characters through its
  // decoder (it has no other end mark).
  void queueCarrier(int n) { while (n-- > 0 && push(kCarrier)) {} }
  size_t pending() const override { return queue_.size(); }
  // True while a queued character is going out (not during the idle pattern).
  bool sendingChar() const override { return sendingChar_.load(); }
  void clearQueue() override { queue_.clear(); }
  // Start from silence at the next generate(), whatever was going out.
  void restart() override { restart_.store(true); }

  // Consumer (audio thread) side.
  void generate(float* out, size_t n) override;
  // True while anything is going out: a character, the idle pattern or a ramp.
  bool busy() const override { return busy_.load(); }
  // Characters whose transmission has started, for echoing to the screen.
  size_t takeSentChars(uint8_t* out, size_t max) override { return sent_.pop(out, max); }

 private:
  static constexpr uint8_t kCarrier = 0x80;   // queue entry: one symbol of postamble
  static constexpr int kHold = 2;             // from nextBit(): a symbol of carrier, not a bit
  enum class Shape { Off, RampUp, Symbol, RampDown };

  bool push(uint8_t v) { return queue_.push(&v, 1) == 1; }
  int nextBit();        // 0, 1, kHold, or -1 when there is nothing to send
  void nextSymbol();

  std::atomic<double> fs_;
  std::atomic<double> carrier_{1500.0};
  std::atomic<double> baud_{31.25};
  std::atomic<float> amplitude_{0.5f};
  std::atomic<int> idle_{static_cast<int>(Idle::Silence)};
  std::atomic<int> preamble_{0};
  std::atomic<bool> qpsk_{false};
  std::atomic<bool> reverse_{false};
  std::atomic<bool> busy_{false};
  std::atomic<bool> sendingChar_{false};
  std::atomic<bool> restart_{false};

  SpscRing<uint8_t> queue_{1 << 12};
  SpscRing<uint8_t> sent_{1 << 12};

  // Audio-thread state.
  Shape shape_ = Shape::Off;
  bool on_ = false;          // the carrier is up
  std::complex<double> from_{1.0, 0.0}, to_{1.0, 0.0};   // its phase at the start and the end of the symbol
  bool qpskNow_ = false, reverseNow_ = false;
  unsigned encoder_ = 0;     // QPSK: the bits last sent
  double symRemain_ = 0;     // samples left in the current symbol (fractional)
  double symLen_ = 1;        // its length
  uint32_t bits_ = 0;        // the character being sent, with its "00"
  int bitsLeft_ = 0;
  int heldBit_ = -1;         // the bit waiting for the ramp up and the preamble to finish
  int preambleLeft_ = 0;
  double phase_ = 0;
};

}  // namespace gtty
