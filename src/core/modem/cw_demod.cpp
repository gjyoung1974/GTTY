// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/cw_demod.h"

#include <algorithm>
#include <cmath>

#include "core/modem/cwsweep/engine.hpp"

namespace gtty {

CwDemod::CwDemod(const CwConfig& c) : cfg_(c) {}
CwDemod::~CwDemod() = default;

void CwDemod::configure(const CwConfig& c) {
  const bool rebuild = c.sampleRate != cfg_.sampleRate;
  cfg_ = c;
  if (rebuild) engine_.reset();
}

void CwDemod::build() {
  cw::EngineConfig ec;
  ec.sampleRate = cfg_.sampleRate;
  ec.fmin = kLoHz;
  ec.fmax = std::min(kHiHz, cfg_.sampleRate / 2 - 100);
  ec.maxChannels = 48;   // more stations than a receiver's passband holds
  engine_ = std::make_unique<cw::Engine>(ec);
  engine_->onText = [this](const cw::ChannelInfo& ch, const std::string& t) { text(ch, t); };
  sinceCheck_ = 0;
  atLineStart_ = lastSpace_ = true;
}

void CwDemod::process(const float* in, size_t n) {
  if (!engine_) build();
  // The pause is looked for at fixed places in the audio, so that the text does not depend
  // on the size of the pieces the audio comes in.
  const size_t every = static_cast<size_t>(cfg_.sampleRate / 10);
  while (n > 0) {
    const size_t m = std::min(n, every - sinceCheck_);
    engine_->processReal(in, m);
    in += m;
    n -= m;
    sinceCheck_ += m;
    if (sinceCheck_ >= every) {
      sinceCheck_ = 0;
      endLineAfterPause();
    }
  }
}

void CwDemod::endLineAfterPause() {
  if (atLineStart_) return;
  cw::ChannelInfo ch;
  if (!followed(ch) || ch.idleSec > kNewLineSec) put('\n');
}

void CwDemod::reset() { engine_.reset(); }

void CwDemod::finish() {
  if (!engine_) return;
  engine_->finish();          // every station prints what it held back: text() keeps ours
  engine_->retune(0, false);  // and the history is no longer looked at
  if (!atLineStart_) put('\n');
}

bool CwDemod::followed(cw::ChannelInfo& out) const {
  if (!engine_) return false;
  bool found = false;
  double best = range();
  for (const cw::ChannelInfo& c : engine_->channels()) {
    const double d = std::fabs(c.offsetHz - cfg_.toneHz);
    if (d > best) continue;
    best = d;
    out = c;
    found = true;
  }
  return found;
}

void CwDemod::text(const cw::ChannelInfo& ch, const std::string& t) {
  if (std::fabs(ch.offsetHz - cfg_.toneHz) > range()) return;
  cw::ChannelInfo ours;
  if (!followed(ours) || ours.id != ch.id) return;
  if (cfg_.squelch > 0 && ch.snrDb < cfg_.squelch * kSquelchSpanDb) return;
  for (char c : t) {
    if (c == ' ') {
      if (!lastSpace_) put(' ');
      continue;
    }
    switch (c) {
      case '+': for (char p : std::string("<AR>")) put(p); break;
      case '>': for (char p : std::string("<SK>")) put(p); break;
      case '&': for (char p : std::string("<AS>")) put(p); break;
      case '(': for (char p : std::string("<KN>")) put(p); break;
      default: put(c);
    }
    ++chars_;
  }
}

void CwDemod::put(char c) {
  atLineStart_ = c == '\n';
  lastSpace_ = c == ' ' || c == '\n';
  if (onChar) onChar(c);
}

DemodStatus CwDemod::status() const {
  DemodStatus st;
  st.chars = chars_;
  cw::ChannelInfo ch;
  if (!followed(ch)) return st;
  st.afcOffsetHz = ch.offsetHz - cfg_.toneHz;
  st.quality = static_cast<float>(std::clamp(ch.snrDb / kSquelchSpanDb, 0.0, 1.0));
  st.markLevel = st.quality;
  st.squelched = cfg_.squelch > 0 && ch.snrDb < cfg_.squelch * kSquelchSpanDb;
  st.wpm = ch.locked ? static_cast<float>(ch.wpm) : 0.f;
  return st;
}

}  // namespace gtty
