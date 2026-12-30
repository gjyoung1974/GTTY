// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/dsp/spectrum.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gtty {

SpectrumAnalyzer::SpectrumAnalyzer(size_t fftSize, double sampleRate, double overlap)
    : fftSize_(fftSize), sampleRate_(sampleRate) {
  hop_ = std::max<size_t>(1, static_cast<size_t>(fftSize * (1.0 - overlap)));
  window_.resize(fftSize);
  // Blackman-Harris window: low sidelobes so strong signals don't smear.
  for (size_t i = 0; i < fftSize; ++i) {
    double x = 2.0 * M_PI * i / (fftSize - 1);
    window_[i] = static_cast<float>(0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) -
                                    0.01168 * std::cos(3 * x));
  }
  buf_.assign(fftSize, 0.f);
  fresh_ = fftSize;   // from the start the whole window counts, as it always did
  in_ = fftwf_alloc_real(fftSize);
  out_ = fftwf_alloc_complex(fftSize / 2 + 1);
  plan_ = fftwf_plan_dft_r2c_1d(static_cast<int>(fftSize), in_, out_, FFTW_ESTIMATE);
}

SpectrumAnalyzer::~SpectrumAnalyzer() {
  fftwf_destroy_plan(plan_);
  fftwf_free(in_);
  fftwf_free(out_);
}

bool SpectrumAnalyzer::process(const float* in, size_t n, std::vector<float>& powerDb) {
  bool ready = false;
  size_t i = 0;
  while (i < n) {
    size_t take = std::min(n - i, fftSize_ - filled_);
    std::memcpy(buf_.data() + filled_, in + i, take * sizeof(float));
    filled_ += take;
    fresh_ = std::min(fftSize_, fresh_ + take);
    i += take;
    if (filled_ == fftSize_) {
      compute(powerDb);
      ready = true;
      // slide by hop
      std::memmove(buf_.data(), buf_.data() + hop_, (fftSize_ - hop_) * sizeof(float));
      filled_ = fftSize_ - hop_;
    }
  }
  return ready;
}

// The samples fed since restart(), or the newest of them from where the level steps up:
// looked for in stretches one hop long, the step being the split with the greatest ratio
// of mean power after it to mean power before it, if that is 10 dB or more.
size_t SpectrumAnalyzer::freshLength() const {
  const size_t segs = fresh_ / hop_;
  if (segs < 2) return fresh_;
  std::vector<double> e(segs);
  for (size_t j = 0; j < segs; ++j) {
    const float* p = buf_.data() + fftSize_ - (segs - j) * hop_;
    double sum = 0;
    for (size_t i = 0; i < hop_; ++i) sum += static_cast<double>(p[i]) * p[i];
    e[j] = sum;
  }
  double total = 0;
  for (double v : e) total += v;
  double before = 0, best = 10.0;
  size_t at = 0;
  for (size_t s = 1; s < segs; ++s) {
    before += e[s - 1];
    double r = ((total - before) / static_cast<double>(segs - s)) / (before / static_cast<double>(s) + 1e-20);
    if (r >= best) { best = r; at = s; }
  }
  return at ? (segs - at) * hop_ : fresh_;
}

void SpectrumAnalyzer::windowFresh(size_t m) {
  const size_t from = fftSize_ - m;
  for (size_t i = 0; i < m; ++i) {
    double x = 2.0 * M_PI * static_cast<double>(i) / static_cast<double>(m - 1);
    double w = 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) - 0.01168 * std::cos(3 * x);
    in_[i] = buf_[from + i] * static_cast<float>(w);
  }
  std::fill(in_ + m, in_ + fftSize_, 0.f);
}

void SpectrumAnalyzer::compute(std::vector<float>& powerDb) {
  const size_t m = fresh_ < fftSize_ ? freshLength() : fftSize_;
  const bool partial = m < fftSize_ && m >= 16;
  if (partial) windowFresh(m);
  else for (size_t i = 0; i < fftSize_; ++i) in_[i] = buf_[i] * window_[i];
  fftwf_execute(plan_);
  powerDb.resize(bins());
  // A window of m samples collects m / fftSize of the noise power: scaled back up, so the
  // noise floor is at its level. (A steady tone then reads low by as much, until the
  // window is full.)
  const float norm = 1.0f / (static_cast<float>(fftSize_) * 0.5f) *
                     (partial ? std::sqrt(static_cast<float>(fftSize_) / static_cast<float>(m)) : 1.f);
  for (size_t k = 0; k < bins(); ++k) {
    float re = out_[k][0] * norm, im = out_[k][1] * norm;
    float p = re * re + im * im;
    powerDb[k] = 10.0f * std::log10(p + 1e-12f);
  }
}

}  // namespace gtty
