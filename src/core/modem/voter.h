// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Decoder voting: aligns the character streams of the parallel engines by
// the sample time at which each character ended and emits a merged
// best-guess stream (confidence-weighted majority per character).
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

#include "core/baudot.h"
#include "core/modem/rtty_demodulator.h"

namespace gtty {

class Voter {
 public:
  // nSlots: number of engines that may vote. holdSamples: how long after a
  // character's end time to wait for late engines before deciding
  // (max engine latency + a margin). charSamples: one character period.
  void configure(int nSlots, double charSamples, uint64_t holdSamples, BaudotVariant v, bool unshiftOnSpace);
  void setVoting(int slot, bool votes);    // engines that are disabled or excluded do not vote
  // How much an engine's opinion counts beside the others' (1 unless set).
  void setWeight(int slot, float weight);
  // Engines built the same way make the same mistakes: the two matched-filter engines
  // print the same wrong character when a carrier comes up in the middle of one, and now
  // and then the same one on noise. Engines given the same witness number count as one
  // witness, and it takes two witnesses to start a transmission. By default every engine
  // is its own witness. Call after configure().
  void setWitness(int slot, int witness);
  void add(int slot, const CodeEvent& e);  // from the engines, in sample-time order per slot
  void advance(uint64_t now);              // closes groups whose hold time has passed
  // Decides every open group now, late engines or not, and prints what was held back: the
  // input has ended (we are about to transmit).
  void finish();
  void reset();

  std::function<void(char)> onChar;
  std::function<void(uint8_t code, float confidence, int agree, int total)> onCode;
  // How sure the engines were of the character just decided, 0..1: the confidence of
  // those that agreed on it, averaged over all that may vote (plainly or by weight,
  // whichever is the larger). Unlike the share of the vote above it stays low on
  // noise, where engines disagree or stay silent.
  float lastStrength() const { return strength_; }

 private:
  struct Group {
    uint64_t t0 = 0;                        // earliest end time seen
    std::vector<int8_t> code;               // per slot, -1 = no vote
    std::vector<float> conf;
  };
  void decide(const Group& g, bool late = false);
  float prior(int code) const;   // how likely a code is before it is read, 1 for the usual ones
  static constexpr float kUnlikely = 0.1f;
  // Noise gate (see decide()). Strength is lastStrength(): about 0.6 when three engines
  // agree on a signal, 0.13 when two disagree on noise. Chosen on simulated contest
  // exchanges with noise between them (vote 30 % character errors without the gate,
  // 3.6 % with it; best single engine 4.5 %) and on continuous text down to -3 dB SNR
  // (0.4 % without, 0.2 % with). With the two matched-filter engines as one witness, two
  // witnesses needed to start, a single witness held back unless it is as sure as that,
  // and the timed end (2026-12-05, tests/bench_channel.cpp --seeds 4, contest traffic,
  // the ML engine voting with a weight of three): white noise at +6 dB 16.4 % to 1.8 %
  // (Correlator alone 5.8 %), mid-latitude moderate fading at +6 dB 18.6 % to 6.1 %
  // (9.4 %); the W6IWI recordings 2.2 % to 2.0 % and 0.9 % to 0.8 %. Continuous text is
  // unchanged on average, and up to 2.4 points worse at -6 dB on the fading channels.
  // (The ML engine's weight is four since 2026-12-27, see Voter::decide.)
  static constexpr float kEnterStrength = 0.4f;   // needed to start a transmission
  static constexpr float kDoubtStrength = 0.2f;   // below this a decision inside one is held back
  static constexpr size_t kMaxDoubtful = 4;       // more held decisions than this end it
  static constexpr double kQuietChars = 3.0;      // so does this long without a sound decision
  struct Pending { uint8_t code; float strength; float confidence; int agree; int total; int backers; };
  void emit(const Pending& p);
  void flushPending();
  void endTransmission();
  std::vector<Pending> pending_;
  bool inSignal_ = false;
  uint64_t lastSound_ = 0;   // when the last decision the engines stood behind was made
  char lastOut_ = 0;         // the last character printed
  std::vector<int> witness_;

  int nSlots_ = 0;
  std::vector<bool> votes_;
  std::vector<float> slotWeight_;
  double charSamples_ = 1;
  uint64_t hold_ = 0;
  std::deque<Group> groups_;
  BaudotDecoder baudot_;
  BaudotVariant variant_ = BaudotVariant::ITA2;
  float strength_ = 0;
};

}  // namespace gtty
