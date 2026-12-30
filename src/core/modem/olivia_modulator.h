// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Olivia and Contestia modulator: queues ASCII characters and generates the tones. A symbol is one tone
// under a raised-cosine envelope two symbol periods long, each overlapping the next by
// half, which keeps the signal inside its band. Characters go out a block at a
// time (64 symbols, in Contestia 32; three characters with 8 tones, five with 32), a short block filled up
// with NUL. As fldigi does it, a transmission starts and ends with a second of two tones
// at the edges of the band, for the far end to tune by.
// queueChar() may be called from one thread while generate() runs in the audio thread
// (lock-free).
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/modem/olivia.h"
#include "core/modem/text_modulator.h"
#include "core/ring_buffer.h"

namespace gtty {

class OliviaModulator : public TextModulator {
 public:
  explicit OliviaModulator(double sampleRate = 48000.0);

  void setSampleRate(double fs) override { fs_.store(fs); }
  // The middle of the band the tones take up.
  void setCarrier(double hz) override { center_.store(hz); }
  void setAmplitude(float a) override { amplitude_.store(a); }
  // Idle::Silence finishes the block being sent and ends; Idle::Keepalive sends blocks of NUL.
  void setIdleMode(Idle m) override { idle_.store(static_cast<int>(m)); }
  // Tones and bandwidth. They, the centre and the sample rate are taken when a
  // transmission starts: set them between transmissions.
  void setParams(const olivia::Params& p) { tones_.store(p.tones); bandwidth_.store(p.bandwidthHz); contestia_.store(p.contestia); }
  // The tones upside down, for a transmitter on the lower sideband.
  void setReverse(bool on) { reverse_.store(on); }
  // The two tones before and after the text.
  void setEdgeTones(bool on) { edgeTones_.store(on); }

  bool queueChar(unsigned char c) override { return c < 128 && queue_.push(&c, 1) == 1; }
  size_t pending() const override { return queue_.size(); }
  bool sendingChar() const override { return sendingChar_.load(); }
  void clearQueue() override { queue_.clear(); }
  void restart() override { restart_.store(true); }

  void generate(float* out, size_t n) override;
  bool busy() const override { return busy_.load(); }
  size_t takeSentChars(uint8_t* out, size_t max) override { return sent_.pop(out, max); }

 private:
  enum class State { Off, Lead, Data, Trail, Tune, TuneDown };
  struct Grain {   // one symbol: a tone under its envelope
    bool on = false;
    double w = 0;       // radians per sample
    double phase = 0;
  };

  bool begin();              // from Off: take the settings and start, if there is anything to send
  bool nextGrain(Grain& g);  // the next symbol, false when the text has run out
  bool loadBlock();
  float edgeToneSample();    // Lead and Trail
  float dataSample();
  float tuneSample();
  void enter(State s);

  std::atomic<double> fs_;
  std::atomic<double> center_{1500.0};
  std::atomic<float> amplitude_{0.5f};
  std::atomic<int> idle_{static_cast<int>(Idle::Silence)};
  std::atomic<int> tones_{8};
  std::atomic<int> bandwidth_{250};
  std::atomic<bool> edgeTones_{true};
  std::atomic<bool> contestia_{false};
  std::atomic<bool> reverse_{false};
  std::atomic<bool> busy_{false};
  std::atomic<bool> sendingChar_{false};
  std::atomic<bool> restart_{false};

  SpscRing<uint8_t> queue_{1 << 12};
  SpscRing<uint8_t> sent_{1 << 12};

  // Audio-thread state.
  State state_ = State::Off;
  int offCount_ = 0;
  double fsNow_ = 48000.0, centerNow_ = 1500.0;
  olivia::Params params_;
  int bits_ = 3;
  double symLen_ = 1536;     // samples per symbol
  double tSym_ = 0;          // samples since the current symbol's envelope began
  Grain cur_, prev_;
  uint8_t block_[olivia::kMaxBlockSymbols] = {};
  int blockLen_ = 64;
  bool reverseNow_ = false;
  int symIdx_ = olivia::kMaxBlockSymbols;
  uint32_t rng_ = 0x2545F491u;
  double toneLen_ = 0;       // samples in one of the four edge-tone segments
  double toneT_ = 0;         // samples into the lead-in or lead-out
  double tonePhase_ = 0;
  double tuneLevel_ = 0;
};

}  // namespace gtty
