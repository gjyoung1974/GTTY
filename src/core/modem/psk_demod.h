// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// PSK demodulator for PSK31 and PSK63 (31.25 and 62.5 baud, Varicode), BPSK and QPSK:
//   complex mixer at the carrier -> low-pass and decimation to 16 samples per symbol
//   -> pulse filter -> symbol timing from the envelope (it dips at every phase reversal)
//   -> differential phase detection (reversal = 0, no reversal = 1) -> Varicode.
// AFC follows the differential phase error, which is unambiguous to a quarter of the
// symbol rate (about 8 Hz in PSK31, 16 Hz in PSK63) either side: a signal has to be
// tuned in that closely.
// QPSK: the phase steps by a quarter turn as well, two bits a symbol, which are the
// output of a convolutional code (rate 1/2, constraint length 5) over the Varicode bits.
// A Viterbi decoder undoes it, 32 symbols late. The quarter turns go the other way round
// on the other sideband, so the receiver has to know which it is on, and AFC has half
// the range.
// DCD (BPSK): the decoder prints once it has seen the row of reversals a transmission
// opens with, or a signal plainly there, and stops at the steady carrier that closes one
// or when the signal has gone; so noise prints nothing between transmissions, squelch or
// not. QPSK has neither mark and goes by the signal being there alone.
// IMD: while the other station idles its signal is two tones a symbol rate apart, and
// what its transmitter adds by distortion is two more, a symbol rate further out. Their
// level against the two is the figure given in a report.
#pragma once
#include <complex>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "core/modem/rtty_demodulator.h"   // DemodStatus, ScopePoint

namespace gtty {

struct PskConfig {
  double carrierHz = 1500.0;     // audio frequency of the carrier
  double baud = 31.25;           // symbol rate: 31.25 (PSK31) or 62.5 (PSK63)
  double sampleRate = 12000.0;   // internal processing rate
  bool afc = true;
  double afcRangeHz = 20.0;      // max AFC excursion from the carrier
  float squelch = 0.0f;          // 0 = off .. 1 = only perfect signals
  bool qpsk = false;
  bool reverse = false;          // QPSK: the receiver is on the lower sideband
  bool dcd = true;               // print only while a signal is there: see above
};

class PskDemod {
 public:
  explicit PskDemod(const PskConfig& c = PskConfig{});

  void configure(const PskConfig& c);
  const PskConfig& config() const { return cfg_; }
  void process(const float* in, size_t n);
  void reset();
  void resetAfc();
  // quality: how closely the phase steps sit on 0 or 180 degrees (noise reads near 0, a
  // clean signal near 1). markLevel carries the signal level; spaceLevel is unused.
  DemodStatus status() const;
  // Moves accumulated phase-scope points to `out`: one per symbol, the phase step from
  // the symbol before as a vector (up = no reversal, down = reversal), length = level.
  void takeScope(std::vector<ScopePoint>& out);

  std::function<void(char)> onChar;   // decoded ASCII character (0..127)

 private:
  using cf = std::complex<float>;

  void design();
  void decimated(cf z);
  void symbol(cf z);
  void bitOut(bool bit);
  void viterbi(float soft0, float soft1);
  void trackDcd(bool bit);
  void measureImd();

  PskConfig cfg_;
  double phase_ = 0;
  double afcOffset_ = 0;

  // Stage 1: low-pass at the input rate, decimating to 16 samples per symbol.
  int decim_ = 24;
  double baud_ = 31.25;          // the symbol rate the decimation gives
  std::vector<float> taps1_;
  std::vector<cf> delay1_;
  size_t pos1_ = 0;
  int count1_ = 0;
  // Stage 2: pulse filter at the decimated rate.
  std::vector<float> taps2_;
  std::vector<cf> delay2_;
  size_t pos2_ = 0;

  // Symbol timing: the envelope by clock phase, and the clock.
  static constexpr int kSps = 16;
  float sync_[kSps] = {};
  double bitClk_ = 0;

  cf prev_{};
  uint32_t shreg_ = 0;

  // QPSK: path metric and the bits decided so far, per state of the encoder (its last four bits).
  static constexpr int kStates = 16;
  static constexpr int kTraceback = 32;
  float metric_[kStates] = {};
  uint64_t path_[kStates] = {};
  int decided_ = 0;    // symbols through the decoder since the reset, up to kTraceback

  // DCD
  bool dcd_ = false;
  bool open_ = true;           // what is decoded now is printed
  uint64_t gate_ = 0;          // QPSK: the DCD symbol by symbol, the latest lowest
  cf slow_{};                  // QPSK: as qual_, over more symbols
  bool ended_ = false;         // closed by a postamble whose carrier has not gone yet
  int zeros_ = 0, ones_ = 0;   // reversals, and symbols without one, in a row
  int lowRun_ = 0;             // symbols in a row with next to no quality

  // IMD: the decimated signal of the last symbols, and the last figure.
  std::vector<cf> imdRing_;
  size_t imdPos_ = 0;
  int sinceImd_ = 0;
  float imdGain_[3] = {1, 1, 1};   // what stage 1 passes at the tones, the products and between them
  float imdDb_ = 0;
  bool imdValid_ = false;
  cf qual_{};          // mean of exp(j * 2 * phase step)
  float quality_ = 0;
  float level_ = 0;    // mean symbol amplitude
  bool squelched_ = false;
  uint64_t chars_ = 0;
  std::vector<ScopePoint> scope_;
};

}  // namespace gtty
