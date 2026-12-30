// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Maximum-likelihood character decoder that keeps its timing through fades.
//
// The matched-filter engines and the correlator find every character on its own: a
// start edge, or a correlation above a threshold. In a deep fade neither is there, the
// character is lost, and the next "start" is often a space bit in the middle of a
// character, so the fade costs more characters than it lasted. A teleprinter signal is
// not a row of unrelated characters, though: a machine sends them back to back, each
// one a fixed time after the last. This engine uses that.
//
//   front end   complex mixers at mark and space and two Hann filters on each, a long one
//               that reads deep into the noise and a short one that follows flutter,
//               computed 16 times a bit; the outputs are kept in rings, so a bit can be
//               read at any instant. The start and stop bits say which filter to use
//   bit         mark envelope minus space envelope over the bit. No threshold control:
//               nothing is compared with a level remembered from before the fade. Only
//               when one tone has stayed well under the other is each read against its
//               own level, so that the tone that is there decides alone
//   character   the start bit must be space and the stop bit mark; of the 32 codes the
//               likeliest is the sign of each data bit. Its score is the sum over the
//               seven bits, its quality the score over the energy in them: about 0.2 on
//               noise, 1 on a clean signal, at any level
//   timing      after a character the next is expected one character period on (7, 7.5
//               or 8 bits, learned from the signal). Instants half a bit either side are
//               scored, less a penalty for the distance from the expected one, and the
//               best is taken however weak it is. Only a mark at the signal's level where
//               the start bit should be changes that: the sender has paused, and the next
//               start edge is waited for
//   doubt       a character whose start or stop bit reads wrong, or of low quality, does
//               not move the timing and is held back. A sound one after it prints what
//               was held (it was a fade); a run of them, or start and stop bits that
//               read at random for a while, ends the transmission and drops them
//   framing     doubt on a strong signal means the framing is off by a bit or more: the
//               start and stop bits of the last few characters are tried at every other
//               instant of the character period, and a clearly better one is taken
//   noise       one character out of nothing is held back until a second sound one
//               follows it, or a steady mark does
#pragma once
#include <complex>
#include <vector>

#include "core/baudot.h"
#include "core/modem/rtty_demodulator.h"

namespace gtty {

class MlDemod : public RttyDemodulator {
 public:
  explicit MlDemod(const DemodConfig& c, const char* name = "ML");

  const char* name() const override { return name_; }
  void configure(const DemodConfig& c) override;
  const DemodConfig& config() const override { return cfg_; }
  void process(const float* in, size_t n) override;
  void reset() override;
  void resetAfc() override;
  void setAfcOffset(double offset) override;
  DemodStatus status() const override;
  void takeScope(std::vector<ScopePoint>& out) override;
  // A character is decided once the half bit after it and the latest instant tried for
  // it have been filtered.
  uint64_t latencySamples() const override { return static_cast<uint64_t>(1.25 * spb_ + delay_); }

  // Thresholds are on the quality of a character (see above). Measured with
  // tools/bench_rtty.py on the W6IWI recordings and on ten minutes of noise; the
  // numbers are in docs/ARCHITECTURE.md.
  struct Tuning {
    // Each tone goes through two Hann filters, in bits. The long one has the noise
    // bandwidth of a matched filter (1.5 / length: 45 Hz at 45.45 baud) and reads 2 to
    // 3 dB deeper into the noise. The short one follows a signal that flutter spreads by
    // tens of Hz, where the long one smears a bit into the next. tests/bench_channel,
    // 2026-12-26, mean error of the engine over 30 points of continuous text: 26.0 % with
    // one filter of 1 bit, 23.8 % of 1.25, 22.8 % of 1.5, 22.9 % of 1.75; but on the
    // channels with 10 Hz of Doppler spread and more at +10 dB, 4.3 % with 1 bit and
    // 10.0 % with 1.5, which is what the short one beside it is for.
    double filterBits = 1.5;
    double fastFilterBits = 1.0;
    double filterChoiceGain = 0.1;    // how fast the fit of start and stop bits through each filter is averaged, per character
    double filterChoiceMargin = 0.03; // the short filter is used while its fit is this much ahead of the long one's
    // One tone gone (toneDecision): the weaker tone's level under apartFrom of the
    // stronger's for about apartAfterBits, each tone starts to be read against its own
    // level; under apartFull it is read so alone. 0 and 0: never.
    double apartFrom = 0.5;
    double apartFull = 0.2;
    double apartAfterBits = 45;
    double acquire = 0.65;       // to start on a signal from nothing
    double reacquire = 0.40;     // a start edge after an idle gap inside a transmission
    double doubt = 0.35;         // below this a character is held back
    int maxDoubtful = 12;        // this many held in a row end the transmission
    double presenceGain = 0.2;   // how fast the fit of start and stop bits is averaged, per character
    double lost = 0.25;          // the transmission has ended when that average falls below this
    double timingPenalty = 1.5;  // per bit off the expected instant, in bits' worth of score
    double timingGain = 0.5;     // how far the timing follows one sound character
    double stopWeight = 0.5;     // of the half bit after the first stop bit, in choosing the timing
    double periodGain = 0.1;     // how fast the character period follows the signal
    double pause = 0.4;          // a start bit that reads mark at this share of the signal's level: the sender paused
    double steadyMark = 0.6;     // seven bits of mark this clear after one character confirm a signal
    double levelHold = 0.95;     // the level is the highest of the last characters, falling this much per character
    int frameChars = 5;          // characters the framing is checked over
    double frameFit = 0.6;       // start and stop bits must fit this well in another framing ...
    double frameGain = 0.4;      // ... and this much better than in the one in use, to change to it
  };
  Tuning& tuning() { return tune_; }

 private:
  using cf = std::complex<float>;
  struct Channel {
    double phase = 0, inc = 0;
    std::vector<cf> delay;
    size_t pos = 0;
    float env = 0, peak = 1e-3f;
    void setFreq(double f, double fs) { inc = 2.0 * M_PI * f / fs; }
  };
  // A character read at one instant.
  struct Eval {
    float l[7] = {};     // mark minus space envelope of start bit, data bits, stop bit
    float stopMore = 0;  // the same over the bit that ends half a bit after the stop bit
    float energy = 0;    // sum of both envelopes over the seven bits
    float score = 0;     // of the best character: start space, stop mark, data bits as they read
    float idle = 0;      // of seven mark bits
    uint8_t code = 0;
    float quality() const { return energy > 0 ? score / energy : 0.f; }
  };

  void mix(Channel& ch, float x);
  cf filter(const Channel& ch, const std::vector<float>& taps, size_t skip) const;
  bool available(double tau) const;
  float toneDecision(float em, float es, float M, float S, float w) const;
  bool bit(double end, float& l, float& energy, bool fast) const;
  bool evaluate(double tau, Eval& e) const;
  bool evaluate(double tau, Eval& e, bool fast) const;
  static float frameFit(const Eval& e);
  void chooseFilter(double tau);
  bool startsHere(const Eval& e, double need) const;
  void refine(double& tau, Eval& e) const;
  bool sound(const Eval& e) const;
  double timingScore(const Eval& e) const;
  double framing(double tau, double shift, int chars) const;
  bool reframe(double pred, double& tau, int chars) const;
  void run();
  void accept(double tau, const Eval& e, double track);
  void confirm();
  void loseSignal(double resumeAt);
  void print(uint8_t code);
  void applyAfc(double tau, const Eval& e);

  const char* name_;
  DemodConfig cfg_;
  Tuning tune_;
  std::vector<float> taps_, fastTaps_;
  Channel mark_, space_;
  double spb_ = 1;           // input samples per bit
  double delay_ = 0;         // input samples from the end of a bit to the filter output that reads it
  size_t step_ = 1;          // input samples between filter outputs
  double afcOffset_ = 0;

  // Filter outputs, one every step_ input samples: entry g was computed after
  // (g + 1) * step_ input samples and covers the bit that ended there.
  static constexpr size_t kRing = 1 << 12;
  std::vector<cf> zm_, zs_, zmFast_, zsFast_;   // through the long filter and the short one
  std::vector<float> lm_, ls_, lw_;   // at the same instants: the level of each tone, and how far one of them has gone (0 to 1)
  float markLevel_ = 0, spaceLevel_ = 0, levelUp_ = 1, levelDown_ = 1;
  float markSteady_ = 0, spaceSteady_ = 0, levelSteady_ = 1;
  uint64_t grid_ = 0;        // filter outputs computed so far
  uint64_t pos_ = 0;         // input samples processed
  size_t untilOutput_ = 0;

  enum class St { Search, Sync } st_ = St::Search;
  bool inSignal_ = false;    // a transmission is being received
  double cursor_ = 0;        // Search: next start instant to try (input samples)
  double last_ = 0;          // Sync: where the character before is taken to have started
  double lastSound_ = 0;     // start of the last sound character
  bool lastWasSound_ = false;
  double period_ = 0;        // character period in input samples
  bool useFast_ = false;     // the short filter reads this signal better
  float fitLong_ = 0, fitFast_ = 0;
  int periodN_ = 0;          // intervals it has been measured over since the last search
  double lastTau_ = 0;       // where the last sound character was read
  int run_ = 0;              // characters accepted since the last search
  int doubtful_ = 0;         // characters in a row held back
  std::vector<uint8_t> held_;
  float level_ = 0;          // mean bit reading of the strongest of the last sound characters
  float presence_ = 0;       // running fit of the start and stop bits: 1 on a signal, 0 on noise

  float quality_ = 0;
  uint64_t chars_ = 0, framingErrors_ = 0;
  BaudotDecoder baudot_;
  std::vector<ScopePoint> scope_;
};

}  // namespace gtty
