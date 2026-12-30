// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Windowed power spectrum for the waterfall display (FFTW, single precision).
#pragma once
#include <complex>
#include <cstddef>
#include <vector>

#include <fftw3.h>

namespace gtty {

class SpectrumAnalyzer {
 public:
  // fftSize must be even. Produces fftSize/2 + 1 bins from 0 to sampleRate/2.
  SpectrumAnalyzer(size_t fftSize, double sampleRate, double overlap = 0.5);
  ~SpectrumAnalyzer();
  SpectrumAnalyzer(const SpectrumAnalyzer&) = delete;
  SpectrumAnalyzer& operator=(const SpectrumAnalyzer&) = delete;

  size_t bins() const { return fftSize_ / 2 + 1; }
  double binHz() const { return sampleRate_ / static_cast<double>(fftSize_); }

  // Feed samples; returns true each time a new spectrum frame is ready in power().
  // Averages frames computed in between (call power() after each true).
  bool process(const float* in, size_t n, std::vector<float>& powerDb);

  // What has been fed so far no longer counts: the frames that follow are made from the
  // samples fed after this, however few. Until a whole transform of them has arrived the
  // window is as long as what there is, so noise reads at its level from the first frame
  // (with less resolution), where the full window would still be looking at what was
  // before. For the return to receive: the receiver is fed silence while transmitting,
  // and the waterfall took a third of a second to come back (issue #98). A rig is silent
  // for a while longer after it unkeys (an FT-710 for 0.2 s), so where the level steps up
  // by 10 dB or more inside what was fed since, the window starts at the step.
  void restart() { fresh_ = 0; }

 private:
  void compute(std::vector<float>& powerDb);
  size_t freshLength() const;    // how many of the newest samples a frame after restart() is made from
  void windowFresh(size_t m);    // in_ from the newest m samples, in a window that long
  size_t fftSize_;
  double sampleRate_;
  size_t hop_;
  std::vector<float> window_;
  std::vector<float> buf_;  // sample FIFO
  size_t filled_ = 0;
  size_t fresh_ = 0;        // samples in buf_ fed since restart(), fftSize_ at most
  float* in_ = nullptr;
  fftwf_complex* out_ = nullptr;
  fftwf_plan plan_{};
};

}  // namespace gtty
