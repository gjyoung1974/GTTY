// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Abstract RTTY demodulator interface. Concrete decoders (matched filter,
// correlator, maximum-likelihood, ...) run side by side in a DecoderBank.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/rtty_params.h"

namespace gtty {

struct DemodConfig {
  RttyParams params;
  double sampleRate = 12000.0;   // internal processing rate
  bool atc = true;               // automatic threshold control
  bool afc = true;               // automatic frequency control
  bool spectralAfc = false;      // experimental wide acquisition before tracking
  double afcRangeHz = 60.0;      // max AFC excursion from the nominal mark frequency
  double filterLengthBits = 1.0; // matched filter length in bit periods
  int matchedWindow = 1;         // 0 boxcar, 1 Hann (raised cosine)
  double atcTauSec = 0.25;       // ATC peak-follower time constant
  double bitWindow = 0.33;       // fraction of the bit period integrated around each bit center
  double afcGain = 0.35;         // fraction of the measured error applied per character
  float squelch = 0.0f;          // 0 = off .. 1 = only perfect signals
  // Correlator engine: how strongly the start (space) and stop (mark) cells must
  // read, and the mean per-bit correlation needed to accept a character.
  // On the +-1 soft-decision scale (a clean tone reads ~1). tools/bench_rtty.py on the
  // W6IWI recordings, over the lines printed (its "printed" column): 0.03 / 0.30 gave
  // CER 6.4 % (40 m fading) and 4.3 % (20 m QSB); 0.24 / 0.36 gave 11.8 % / 5.7 %.
  double corrEdgeThreshold = 0.03;
  double corrAcceptScore = 0.30;
};

// AFC measures the frequency of a tone only while that tone stands at this share or more of
// the stronger tone's level (-12 dB). In a selective fade, behind a notch or at a filter
// edge one tone is gone: what its filter still holds is noise and the skirt of the other
// tone, a shift away, and following that walks the decoder off a signal it was reading.
// MMTTY's AFC keeps still for the same reason unless both tones stand out of the noise.
constexpr float kAfcTonePresent = 0.25f;

// The soft decision with ATC, in [-1, 1], positive for mark, from the envelopes now (m, s)
// and their peak followers (M, S). Two rules, and which one depends on how far apart the
// two levels have been:
//
//   levels alike    d = m/M - s/S. Each tone against its own level, the threshold at zero.
//                   It does not matter that the levels are out of date, and in flutter they
//                   are: the fades are shorter than the followers' memory.
//   levels apart    d = ((m - M/2) M - (s - S/2) S) / ((M^2 + S^2) / 2). Each tone against
//                   half its level, counted by that level: the stronger tone decides, as
//                   far as it is the stronger, and with one tone gone the other is read
//                   alone, on or off (Kok Chen W7AY's ATC; fldigi's is the same). The first
//                   rule would bring the tone that is not there up to full scale, and the
//                   noise in its filter would weigh as much as the tone being read.
//
// The second needs levels that are right, and they are when they have stayed apart: a
// selective fade of a second or more, a notch, a filter edge. They are not in flutter
// (alone, the second rule read ten times worse there: bench_channel, high-moderate at
// 10 dB, 4.8 % to 42.5 %), nor in the first character of a transmission that begins on its
// start bit, when one tone has a level and the other has not been heard yet. So the share
// of the second rule follows how far apart the levels are (none within 6 dB, all of it
// from 14 dB) with a time constant of kAtcApartTauSec, and starts at none. At 0.6 s the
// flutter channels lose half of what they lost at 0.2 s (best guess on high-disturbed:
// 25.9 % before, 26.5 % against 27.3 %) and one tone alone reads as well.
constexpr double kAtcApartTauSec = 0.6;

// How much of the second rule the two levels ask for now: none within 6 dB of each other,
// all of it from 14 dB.
inline float atcApartWanted(float M, float S) {
  const float hi = std::max(M, S), lo = std::min(M, S);
  return hi > 0 ? std::clamp((0.5f - lo / hi) / 0.3f, 0.f, 1.f) : 0.f;
}

class AtcDecision {
 public:
  void setSampleRate(double fs) { gain_ = static_cast<float>(1.0 / (kAtcApartTauSec * fs)); }
  void reset() { apart_ = 0; }
  float operator()(float m, float M, float s, float S) {
    apart_ += gain_ * (atcApartWanted(M, S) - apart_);
    const float alike = m / M - s / S;
    if (apart_ < 1e-3f) return alike;
    const float apart = ((m - 0.5f * M) * M - (s - 0.5f * S) * S) / (0.5f * (M * M + S * S));
    return apart_ * apart + (1.f - apart_) * alike;
  }

 private:
  float gain_ = 0, apart_ = 0;   // apart_: the share of the second rule, 0 to 1
};

struct ScopePoint { float x, y; };

// One decoded 5-bit code with the information a voter needs: whether framing
// was valid, how confident the decoder is (0..1) and when the character ended
// (sample index on the decoder's input clock), so parallel engines can be aligned.
struct CodeEvent {
  uint8_t code = 0;
  bool valid = true;
  float confidence = 0;
  uint64_t sample = 0;
};

struct DemodStatus {
  double afcOffsetHz = 0;      // current mark frequency minus nominal
  float quality = 0;           // 0..1
  float markLevel = 0, spaceLevel = 0;  // normalized 0..1
  bool squelched = false;
  uint64_t chars = 0, framingErrors = 0;
  // PSK: the third-order products of the idling signal against its two tones, in dB
  // (negative; -30 is a clean transmitter), when the station has idled long enough to measure.
  bool imdValid = false;
  float imdDb = 0;
  // CW: the speed of the station being read, in words per minute; 0 while there is none.
  float wpm = 0;
};

class RttyDemodulator {
 public:
  virtual ~RttyDemodulator() = default;
  virtual const char* name() const = 0;
  virtual void configure(const DemodConfig& c) = 0;
  virtual const DemodConfig& config() const = 0;
  virtual void process(const float* in, size_t n) = 0;
  virtual void reset() = 0;
  virtual void resetAfc() = 0;
  // Engines with an independent frequency estimator need not accept a starting offset.
  virtual void setAfcOffset(double) {}
  virtual DemodStatus status() const = 0;
  // Moves accumulated XY-scope points (mark vs space bandpass outputs) to `out`.
  virtual void takeScope(std::vector<ScopePoint>& out) = 0;

  // Output latency in input samples: how long after a character ends the
  // decoder reports it. The voter waits this long before closing a vote.
  virtual uint64_t latencySamples() const { return 0; }

  std::function<void(char)> onChar;                 // decoded printable character
  std::function<void(const CodeEvent&)> onCode;     // raw 5-bit code with timing and confidence
};

// Behavior presets for the matched-filter engines (2Tone/MMTTY-style modes).
enum class DecoderMode { Normal = 0, Selective = 1, Flutter = 2, Custom = 3 };
const char* decoderModeName(DecoderMode m);
// Applies the preset's filter length, window and ATC time constant; Custom leaves them.
void applyDecoderMode(DemodConfig& c, DecoderMode m);

}  // namespace gtty
