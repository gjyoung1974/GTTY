// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Olivia and Contestia demodulator:
//   complex mixer at the centre of the band -> low-pass and decimation -> a spectrum four
//   times per symbol, through the window the transmitted symbol is shaped with -> the
//   power on each tone -> a soft value per bit of the symbol -> the block code.
// Nothing in the signal marks where a symbol or a block begins, or exactly where the
// tones are. So every candidate is decoded: four timings per symbol, each of the 64
// symbols a block could start on, and a row of frequency offsets half a tone spacing
// apart. A block decoded in step stands out by its score (see olivia::BlockResult); the
// scores of each candidate are averaged over a few blocks and the best one that clears
// the threshold is printed. Its text is held back by two blocks (or as many as are set), so
// that a signal found on its second or third block is still printed from its first.
#pragma once
#include <complex>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "core/modem/olivia.h"
#include "core/modem/rtty_demodulator.h"   // DemodStatus

namespace gtty {

struct OliviaConfig {
  double centerHz = 1500.0;      // audio frequency of the middle of the band
  double sampleRate = 12000.0;   // processing rate: a multiple of twice the bandwidth
  int tones = 8;
  int bandwidthHz = 250;
  bool contestia = false;        // blocks of 32 symbols and 6-bit characters
  bool reverse = false;          // the tones upside down: the receiver is on the lower sideband
  int holdBlocks = 2;            // blocks the text is held back by, 0..kMaxHoldBlocks; a signal is taken
                                 // for one after as many good blocks plus one, so less hold prints more noise
  bool afc = true;               // look for the signal either side of the centre
  double searchHz = -1.0;        // how far; negative for a quarter of the bandwidth
  float squelch = 0.0f;          // 0 = print whatever the block code accepts .. 1 = only strong signals
};

class OliviaDemod {
 public:
  explicit OliviaDemod(const OliviaConfig& c = OliviaConfig{});

  void configure(const OliviaConfig& c);
  const OliviaConfig& config() const { return cfg_; }
  void process(const float* in, size_t n);
  void reset();
  void resetAfc();   // forget the signal found and search again
  // Print the blocks still held back, without waiting for the ones that would release
  // them, and what has come in of the block being received if that is enough to read:
  // at the end of a recording, or when the transmitter is keyed. Then search again.
  void finish();
  // quality: how far the blocks of the signal found stand out of noise (0 with none found).
  // afcOffsetHz: where it is, from the centre. markLevel: the level in the band.
  DemodStatus status() const;
  // From the last sample of a block to its text: the blocks it is held back by.
  double holdSeconds() const { return hold_ * params_.blockSeconds(); }
  // For tuning by eye: the level at every half tone spacing across the band and
  // kToneMargin tone spacings either side of it, averaged over the last second or so, the
  // strongest at 1 and noise near 0. Tone k of the mode is entry 2 * (kToneMargin + k): tuned in, the
  // signal fills those and leaves the entries between and outside them empty.
  void toneLevels(std::vector<float>& out) const;
  static constexpr int kToneMargin = 2;

  std::function<void(char)> onChar;   // decoded ASCII character (8..127)

  static constexpr int kSlices = 4;       // spectra, and so timings tried, per symbol
  static constexpr int kMaxHoldBlocks = 2;

 private:
  using cf = std::complex<float>;

  void design();
  void decimated(cf z);
  void slice();
  void blockEnd();
  bool print(const olivia::BlockResult& block, float needed);
  void lockedTiming(int& sl, int64_t& phase) const;
  void fft(std::vector<cf>& a) const;
  void softBits(int offset, float* out) const;
  float lockThreshold() const;
  float deviations(float score) const;
  size_t candidate(int off, int sl, int phase) const {
    return (static_cast<size_t>(off) * kSlices + sl) * block_ + phase;
  }

  OliviaConfig cfg_;
  olivia::Params params_;
  int bits_ = 3;
  int block_ = 64;         // symbols in a block
  int hold_ = 2;
  float noiseScore_ = 2.76f;   // what a block of noise scores,
  float spread_ = 0.25f;       // and how far that varies

  // Mixer and decimation to `over_` times the bandwidth.
  double phase_ = 0;
  int decim_ = 12;
  std::vector<float> taps_;
  std::vector<cf> delay_;
  size_t pos_ = 0;
  int count_ = 0;

  // Spectra: the last two symbol periods, windowed, every quarter of a symbol.
  int symLen_ = 32;     // decimated samples per symbol
  int fftLen_ = 64;     // two symbols: the bins are half a tone spacing apart
  int step_ = 8;
  std::vector<cf> ring_;
  size_t ringPos_ = 0;
  int sinceSlice_ = 0;
  std::vector<float> window_;
  std::vector<cf> twiddle_;
  std::vector<int> bitrev_;
  mutable std::vector<cf> work_;
  std::vector<float> power_;       // by bin, the centre in the middle
  std::vector<uint8_t> toneBits_;  // the symbol a tone stands for

  // Candidates: frequency offset (in bins) x timing x block start.
  int margin_ = 0;                 // offsets tried either side
  int offsets_ = 1;
  std::vector<float> soft_;        // per offset and timing: 64 symbols of soft bits
  std::vector<float> metric_;      // per candidate: its score, averaged
  std::vector<olivia::BlockResult> held_;   // per candidate: its last hold_ + 1 blocks
  std::vector<uint8_t> run_;                // per candidate: blocks in a row that looked like a signal
  uint32_t symCount_[kSlices] = {};
  uint64_t tick_ = 0;

  bool locked_ = false;
  size_t lock_ = 0;
  uint64_t lastEnd_ = 0;      // the block end last dealt with, in spectra since the reset
  bool seenEnd_ = false;
  float lastScore_ = 0;       // of the block before the latest, in deviations
  int sound_ = 0;             // blocks in a row good enough to print

  std::vector<float> toneLevel_;

  float level_ = 0;
  uint64_t chars_ = 0;
};

}  // namespace gtty
