// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/decoder_bank.h"

#include "core/modem/codec2_demod.h"
#include "core/modem/correlator_demod.h"
#include "core/modem/matched_filter_demod.h"
#include "core/modem/ml_demod.h"

namespace gtty {

const char* decoderModeName(DecoderMode m) {
  switch (m) {
    case DecoderMode::Normal: return "Normal";
    case DecoderMode::Selective: return "Selective";
    case DecoderMode::Flutter: return "Flutter";
    default: return "Custom";
  }
}

void applyDecoderMode(DemodConfig& c, DecoderMode m) {
  switch (m) {
    // Values chosen with tools/bench_rtty.py on the W6IWI off-air recordings on
    // 2026-11-08. Character error rate over the whole transmission, 40 m weak and
    // fading / 20 m QSB, as measured on 2026-12-04:
    //   Normal    0.6-bit Hann, 0.3 s ATC             5.4 % / 1.5 %
    //   Selective 1.0-bit Hann, 0.25 s ATC            7.3 % / 1.4 %  (narrower: best on the stronger signal, crowded bands)
    //   Flutter   0.5-bit Hann, 0.3 s ATC, 25 % cell  6.7 % / 1.8 %  (wider, faster; for flutter paths)
    // When they were chosen the scorer counted only the lines a decoder printed (the
    // "printed" column now): 9.0 % / 4.3 %, 12.5 % / 3.4 % and 12.3 % / 5.6 %, against
    // 10.3 % / 4.1 % for the former defaults (0.7-bit Hann, 1 s ATC) and 23.9 % / 5.2 %
    // for a 0.5-bit boxcar with an 80 ms ATC.
    case DecoderMode::Normal:
      c.filterLengthBits = 0.6; c.matchedWindow = 1; c.atcTauSec = 0.3; c.bitWindow = 0.33;
      break;
    case DecoderMode::Selective:
      c.filterLengthBits = 1.0; c.matchedWindow = 1; c.atcTauSec = 0.25; c.bitWindow = 0.33;
      break;
    case DecoderMode::Flutter:
      c.filterLengthBits = 0.5; c.matchedWindow = 1; c.atcTauSec = 0.3; c.bitWindow = 0.25;
      break;
    case DecoderMode::Custom:
      break;
  }
}

int DecoderBank::add(const std::string& label, std::unique_ptr<RttyDemodulator> d) {
  int idx = static_cast<int>(slots_.size());
  d->onChar = [this, idx](char c) { if (onChar) onChar(idx, c); };
  d->onCode = [this, idx](const CodeEvent& e) { if (onCode) onCode(idx, e); };
  slots_.push_back({label, std::move(d)});
  return idx;
}

void DecoderBank::process(const float* in, size_t n) {
  for (auto& s : slots_)
    if (s.enabled) s.demod->process(in, n);
}

void DecoderBank::configureAll(const DemodConfig& base) {
  for (auto& s : slots_) {
    DemodConfig c = s.demod->config();
    c.params = base.params;
    c.sampleRate = base.sampleRate;
    c.atc = base.atc;
    c.afc = base.afc;
    c.afcRangeHz = base.afcRangeHz;
    c.squelch = base.squelch;
    c.afcGain = base.afcGain;
    c.corrEdgeThreshold = base.corrEdgeThreshold;
    c.corrAcceptScore = base.corrAcceptScore;
    s.demod->configure(c);
  }
}

void DecoderBank::resetAfcAll() {
  for (auto& s : slots_) s.demod->resetAfc();
}

void addDefaultDecoders(DecoderBank& bank, const DemodConfig& base) {
  DemodConfig a = base;
  applyDecoderMode(a, DecoderMode::Normal);
  bank.add("A", std::make_unique<MatchedFilterDemod>(a, "A"));

  DemodConfig b = base;
  // B is the narrow one beside A's wide one: on tests/bench_channel a one-bit filter reads
  // the weak signals A loses (B's mean error over 30 points of continuous text 40.9 % as
  // Flutter, 33.6 % as Selective), and the best guess gains from having both.
  applyDecoderMode(b, DecoderMode::Selective);
  bank.add("B", std::make_unique<MatchedFilterDemod>(b, "B"));

  bank.add("Correlator", std::make_unique<CorrelatorDemod>(base));
  bank.add("ML", std::make_unique<MlDemod>(base));

  if (codec2Available()) {
    int i = bank.add("codec2", std::make_unique<Codec2Demod>(base));
    bank.slot(i).enabled = false;   // comparison engine: opt in from Preferences
    bank.slot(i).votes = false;     // half a second behind the others
  }
}

}  // namespace gtty
