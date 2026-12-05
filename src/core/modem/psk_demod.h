// BPSK demodulator for PSK31 and PSK63 (31.25 and 62.5 baud, Varicode):
//   complex mixer at the carrier -> low-pass and decimation to 16 samples per symbol
//   -> pulse filter -> symbol timing from the envelope (it dips at every phase reversal)
//   -> differential phase detection (reversal = 0, no reversal = 1) -> Varicode.
// AFC follows the differential phase error, which is unambiguous to a quarter of the
// symbol rate (about 8 Hz in PSK31, 16 Hz in PSK63) either side: a signal has to be
// tuned in that closely.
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
  cf qual_{};          // mean of exp(j * 2 * phase step)
  float quality_ = 0;
  float level_ = 0;    // mean symbol amplitude
  bool squelched_ = false;
  uint64_t chars_ = 0;
  std::vector<ScopePoint> scope_;
};

}  // namespace gtty
