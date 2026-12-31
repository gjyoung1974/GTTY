// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Morse code for sending: text -> timed key elements, a keyed sine tone generator for the
// CW identifier, and the modulator of the CW mode's keyed audio tone.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/modem/text_modulator.h"
#include "core/ring_buffer.h"

namespace gtty {

struct CwElement {
  bool on;
  double seconds;
};

// The dits and dahs of a character as ".-", or null when it has no code here. Either case.
const char* morseCode(char c);

// PARIS timing: dit = 1.2 / wpm seconds. Unknown characters are skipped.
std::vector<CwElement> morseElements(const std::string& text, double wpm);
double cwDuration(const std::vector<CwElement>& el);
// How long a keyer takes over `text` when it follows other text: each character with the
// gap after it, a space as what it adds to make a word gap.
double morseSeconds(const std::string& text, double wpm);

class CwTone {
 public:
  void prepare(const std::vector<CwElement>& el, double sampleRate, double toneHz, float amplitude);
  void generate(float* out, size_t n);   // audio thread; zeros once finished
  bool finished() const { return done_.load(); }

 private:
  std::vector<CwElement> el_;
  size_t idx_ = 0;
  double remain_ = 0;       // samples left in the current element
  double fs_ = 48000, phase_ = 0, inc_ = 0;
  float amp_ = 0.5f, env_ = 0;
  std::atomic<bool> done_{true};
};

// CW as a keyed audio tone, for a transmitter on a sideband: characters are queued from one
// thread and keyed in the audio thread (lock-free), at a speed that may change between
// characters. There is no idle signal in CW: with nothing queued the key is up, or down
// for Tune (Idle::Carrier).
class CwModulator : public TextModulator {
 public:
  void setSampleRate(double fs) override { fs_.store(fs); }
  void setCarrier(double hz) override { tone_.store(hz); }
  void setAmplitude(float a) override { amplitude_.store(a); }
  void setIdleMode(Idle m) override { idle_.store(static_cast<int>(m)); }
  void setWpm(double wpm) { wpm_.store(wpm > 0 ? wpm : 20.0); }

  // Producer side. A space or a line end is a word gap; a character without a code is
  // refused.
  bool queueChar(unsigned char c) override;
  size_t pending() const override { return queue_.size(); }
  bool sendingChar() const override { return sendingChar_.load(); }
  void clearQueue() override { queue_.clear(); }
  void restart() override { restart_.store(true); }

  // Consumer (audio thread) side.
  void generate(float* out, size_t n) override;
  bool busy() const override { return busy_.load(); }
  size_t takeSentChars(uint8_t* out, size_t max) override { return sent_.pop(out, max); }

 private:
  struct Seg { bool on; double samples; };
  bool nextChar();   // loads seg_ with the next queued character; false when there is none

  std::atomic<double> fs_{48000.0};
  std::atomic<double> tone_{700.0};
  std::atomic<double> wpm_{20.0};
  std::atomic<float> amplitude_{0.5f};
  std::atomic<int> idle_{static_cast<int>(Idle::Silence)};
  std::atomic<bool> busy_{false};
  std::atomic<bool> sendingChar_{false};
  std::atomic<bool> restart_{false};

  SpscRing<uint8_t> queue_{1 << 12};
  SpscRing<uint8_t> sent_{1 << 12};

  // Audio-thread state.
  Seg seg_[16] = {};
  int segCount_ = 0, segIdx_ = 0;
  double remain_ = 0;      // samples left in seg_[segIdx_]
  bool gapOwed_ = false;   // the last character's own gap has gone out: a word gap adds the rest
  double phase_ = 0;
  float env_ = 0;          // 0..1 along the edge, shaped as a raised cosine
};

}  // namespace gtty
