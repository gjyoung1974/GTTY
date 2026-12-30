// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// What the transmitter needs of a modem that sends text as audio (PSK, Olivia): a queue
// of characters filled from one thread and audio generated in the audio thread.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gtty {

class TextModulator {
 public:
  // What goes out while nothing is queued: nothing (the transmission runs out and ends),
  // a steady carrier (tune), or the mode's idle signal, which keeps the far end in step
  // (phase reversals in PSK, empty blocks in Olivia).
  enum class Idle { Silence, Carrier, Keepalive };

  virtual ~TextModulator() = default;

  virtual void setSampleRate(double fs) = 0;
  virtual void setCarrier(double hz) = 0;   // the audio frequency of the middle of the signal
  virtual void setAmplitude(float a) = 0;
  virtual void setIdleMode(Idle m) = 0;

  // Producer side.
  virtual bool queueChar(unsigned char c) = 0;
  virtual size_t pending() const = 0;
  // True while queued text is going out (not during the idle signal).
  virtual bool sendingChar() const = 0;
  virtual void clearQueue() = 0;
  // Start from silence at the next generate(), whatever was going out.
  virtual void restart() = 0;

  // Consumer (audio thread) side.
  virtual void generate(float* out, size_t n) = 0;
  // True while anything is going out: text, the idle signal, a ramp, a lead-in or lead-out.
  virtual bool busy() const = 0;
  // Characters whose transmission has started, for echoing to the screen.
  virtual size_t takeSentChars(uint8_t* out, size_t max) = 0;
};

}  // namespace gtty
