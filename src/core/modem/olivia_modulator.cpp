// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/olivia_modulator.h"

#include <algorithm>
#include <cmath>

namespace gtty {

namespace {
constexpr double kTwoPi = 2.0 * M_PI;
constexpr double kEdgeToneSeconds = 0.256;   // each of the four: low, high, low, high
constexpr double kTuneRampSeconds = 0.02;
}  // namespace

OliviaModulator::OliviaModulator(double sampleRate) : fs_(sampleRate) {}

void OliviaModulator::enter(State s) {
  state_ = s;
  toneT_ = 0;
  tonePhase_ = 0;
  if (s == State::Data) {
    cur_ = prev_ = Grain{};
    tSym_ = symLen_;   // the first symbol starts with the first sample
    symIdx_ = blockLen_;
  }
  if (s == State::Off) sendingChar_.store(false);
  busy_.store(s != State::Off);
}

bool OliviaModulator::begin() {
  const Idle idle = static_cast<Idle>(idle_.load());
  if (idle == Idle::Silence && queue_.size() == 0) return false;
  fsNow_ = fs_.load();
  centerNow_ = center_.load();
  params_.tones = tones_.load();
  params_.bandwidthHz = bandwidth_.load();
  params_.contestia = contestia_.load();
  blockLen_ = params_.blockSymbols();
  reverseNow_ = reverse_.load();
  bits_ = std::clamp(params_.bitsPerSymbol(), 1, olivia::kMaxBitsPerSymbol);
  symLen_ = fsNow_ / params_.baud();
  toneLen_ = kEdgeToneSeconds * fsNow_;
  if (idle == Idle::Carrier) { tuneLevel_ = 0; enter(State::Tune); }
  else enter(edgeTones_.load() ? State::Lead : State::Data);
  return true;
}

bool OliviaModulator::loadBlock() {
  uint8_t chars[olivia::kMaxBitsPerSymbol] = {};
  const size_t n = queue_.pop(chars, static_cast<size_t>(bits_));
  if (n == 0 && static_cast<Idle>(idle_.load()) != Idle::Keepalive) return false;
  sendingChar_.store(n > 0);
  if (n > 0) sent_.push(chars, n);
  olivia::encodeBlock(chars, bits_, block_, params_.contestia);
  symIdx_ = 0;
  return true;
}

bool OliviaModulator::nextGrain(Grain& g) {
  if (symIdx_ >= blockLen_ && !loadBlock()) return false;
  int tone = static_cast<int>(olivia::gray(block_[symIdx_++]));
  if (reverseNow_) tone = params_.tones - 1 - tone;
  g.on = true;
  g.w = kTwoPi * params_.toneHz(centerNow_, tone) / fsNow_;
  // Half way between two symbols both are at half level. There the new tone is a quarter
  // turn from the old one, to one side or the other at random: the same tone twice in a
  // row neither adds up nor cancels, and leaves no line in the spectrum. (Two different
  // tones beat as one fades into the other; the level is never above full.)
  if (prev_.on) {
    rng_ = rng_ * 1664525u + 1013904223u;
    const double quarter = (rng_ >> 16) & 1u ? M_PI / 2 : -M_PI / 2;
    g.phase = std::remainder(prev_.phase + (prev_.w - g.w) * symLen_ / 2 + quarter, kTwoPi);
  } else {
    g.phase = 0;
  }
  return true;
}

float OliviaModulator::dataSample() {
  if (tSym_ >= symLen_) {
    tSym_ -= symLen_;
    prev_ = cur_;
    cur_ = Grain{};
    if (!nextGrain(cur_) && !prev_.on) {   // the last symbol has rung out
      sendingChar_.store(false);
      enter(edgeTones_.load() ? State::Trail : State::Off);
      return 0.f;
    }
  }
  // Each envelope is a raised cosine over two symbol periods; two of them overlap.
  double a = 0;
  if (cur_.on) {
    a += (0.5 - 0.5 * std::cos(M_PI * tSym_ / symLen_)) * std::cos(cur_.phase);
    cur_.phase += cur_.w;
  }
  if (prev_.on) {
    a += (0.5 + 0.5 * std::cos(M_PI * tSym_ / symLen_)) * std::cos(prev_.phase);
    prev_.phase += prev_.w;
  }
  tSym_ += 1.0;
  return static_cast<float>(a);
}

float OliviaModulator::edgeToneSample() {
  const int seg = static_cast<int>(toneT_ / toneLen_);
  if (seg >= 4) {
    enter(state_ == State::Lead ? State::Data : State::Off);
    return 0.f;
  }
  const double t = toneT_ - seg * toneLen_;
  if (t < 1.0) tonePhase_ = 0;
  const double ramp = toneLen_ / 8;
  double shape = 1.0;
  if (t < ramp) shape = 0.5 - 0.5 * std::cos(M_PI * t / ramp);
  else if (t > toneLen_ - ramp) shape = 0.5 - 0.5 * std::cos(M_PI * (toneLen_ - t) / ramp);
  const double hz = centerNow_ + ((seg % 2 != 0) != reverseNow_ ? 0.5 : -0.5) * params_.bandwidthHz;
  const double a = shape * std::cos(tonePhase_);
  tonePhase_ += kTwoPi * hz / fsNow_;
  toneT_ += 1.0;
  return static_cast<float>(a);
}

float OliviaModulator::tuneSample() {
  const double stepPerSample = 1.0 / (kTuneRampSeconds * fsNow_);
  if (state_ == State::Tune) {
    if (static_cast<Idle>(idle_.load()) != Idle::Carrier) state_ = State::TuneDown;
    tuneLevel_ = std::min(1.0, tuneLevel_ + stepPerSample);
  } else {
    tuneLevel_ -= stepPerSample;
    if (tuneLevel_ <= 0) { enter(State::Off); return 0.f; }
  }
  const double a = (0.5 - 0.5 * std::cos(M_PI * tuneLevel_)) * std::cos(tonePhase_);
  tonePhase_ += kTwoPi * centerNow_ / fsNow_;
  if (tonePhase_ > kTwoPi) tonePhase_ -= kTwoPi;
  return static_cast<float>(a);
}

void OliviaModulator::generate(float* out, size_t n) {
  if (restart_.exchange(false)) enter(State::Off);
  const float amp = amplitude_.load();
  for (size_t i = 0; i < n; ++i) {
    float a = 0.f;
    // A state that has just ended hands over within the sample.
    for (int pass = 0; pass < 3; ++pass) {
      const State was = state_;
      switch (state_) {
        case State::Off:
          // Silence is looked at again every few milliseconds, so a transmission starts promptly.
          if (--offCount_ <= 0) { offCount_ = 64; begin(); }
          break;
        case State::Lead:
        case State::Trail: a = edgeToneSample(); break;
        case State::Data: a = dataSample(); break;
        case State::Tune:
        case State::TuneDown: a = tuneSample(); break;
      }
      if (state_ == was || state_ == State::Off || state_ == State::TuneDown) break;
    }
    out[i] = amp * a;
  }
}

}  // namespace gtty
