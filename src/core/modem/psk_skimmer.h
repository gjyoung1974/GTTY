// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// PSK Skimmer: a decoder on every PSK signal in the audio passband, like fldigi's signal
// browser. RTTY's Skimmer steps a row of decoders across the band, each wide enough to
// find what is near it. A PSK signal is 31 Hz wide and has to be tuned to within a few
// Hz, so here the signals are looked for in the spectrum the waterfall is drawn from:
// whatever stands out of the noise as a hump one symbol rate wide gets a decoder on its
// centre, which then follows it by AFC and is taken away again when the signal has been
// gone for a while. What is no PSK signal (a carrier, an RTTY tone) gets one too and
// prints nothing: the decoder's DCD waits for a preamble or a signal that reads.
#pragma once
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "core/modem/psk_demod.h"

namespace gtty {

class PskSkimmer {
 public:
  static constexpr size_t kMaxChannels = 24;

  // Signals between loHz and hiHz, at `baud` symbols a second, BPSK or QPSK.
  void configure(double sampleRate, double baud, bool qpsk, bool reverse, double loHz, double hiHz);
  void clear();
  // A power spectrum in dB, `binHz` a bin, as often as the waterfall gets one: averaged,
  // and about once a second searched for signals that have no decoder yet.
  void scan(const std::vector<float>& db, double binHz);
  void process(const float* in, size_t n);
  // Hands out the text decoded since the last call, per signal with its carrier frequency.
  void collect(const std::function<void(double carrierHz, float quality, const std::string& text)>& fn);

  size_t active() const;
  // The carrier of each signal a decoder is on, for tests and the display.
  std::vector<double> carriers() const;

 private:
  struct Channel {
    bool used = false;
    PskDemod demod;
    std::string pending;
    double seconds = 0;       // since the decoder was put on the signal,
    double quiet = 0;         // and since it last read anything or had its DCD open
  };
  double carrierOf(const Channel& c) const { return c.demod.config().carrierHz + c.demod.status().afcOffsetHz; }
  void search(double binHz);

  double fs_ = 12000, baud_ = 31.25, lo_ = 300, hi_ = 3000;
  bool qpsk_ = false, reverse_ = false;
  std::vector<Channel> ch_;
  std::vector<float> avg_;    // linear power per bin
  int frames_ = 0;
  double sinceSearch_ = 0;    // seconds of audio
};

}  // namespace gtty
