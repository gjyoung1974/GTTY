// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/psk_skimmer.h"

#include <algorithm>
#include <cmath>

#include "core/dsp/signal_center.h"

namespace gtty {

namespace {
constexpr double kSearchSeconds = 1.0;
constexpr double kHumpDb = 6.0;        // a signal: this far above the noise over one symbol rate
constexpr double kMinSpacing = 1.2;    // symbol rates between two decoders
constexpr double kGiveUpSeconds = 12;  // without a signal that reads, the decoder goes to the next one
constexpr double kFirstLookSeconds = 4;   // what was never one is dropped sooner
}  // namespace

void PskSkimmer::configure(double sampleRate, double baud, bool qpsk, bool reverse, double loHz, double hiHz) {
  const bool same = sampleRate == fs_ && baud == baud_ && qpsk == qpsk_ && reverse == reverse_ && !ch_.empty();
  fs_ = sampleRate;
  baud_ = baud;
  qpsk_ = qpsk;
  reverse_ = reverse;
  lo_ = loHz;
  hi_ = hiHz;
  if (same) return;   // the range alone: the decoders stay on their signals
  ch_.clear();
  ch_.resize(kMaxChannels);
  for (size_t i = 0; i < ch_.size(); ++i) ch_[i].demod.onChar = [this, i](char c) { ch_[i].pending.push_back(c); };
  avg_.clear();
  frames_ = 0;
  sinceSearch_ = 0;
}

void PskSkimmer::clear() {
  ch_.clear();
  avg_.clear();
  frames_ = 0;
}

size_t PskSkimmer::active() const {
  size_t n = 0;
  for (const auto& c : ch_) n += c.used;
  return n;
}

std::vector<double> PskSkimmer::carriers() const {
  std::vector<double> out;
  for (const auto& c : ch_)
    if (c.used) out.push_back(carrierOf(c));
  return out;
}

void PskSkimmer::process(const float* in, size_t n) {
  const double dt = static_cast<double>(n) / fs_;
  sinceSearch_ += dt;
  for (auto& c : ch_) {
    if (!c.used) continue;
    c.demod.process(in, n);
    c.seconds += dt;
    const DemodStatus st = c.demod.status();
    c.quiet = st.squelched && c.pending.empty() ? c.quiet + dt : 0;
    if (c.quiet > kGiveUpSeconds || (c.quiet > kFirstLookSeconds && c.quiet >= c.seconds)) c.used = false;
  }
  // Two decoders that AFC has brought to the same signal: the later one goes.
  for (size_t i = 0; i < ch_.size(); ++i)
    for (size_t j = i + 1; j < ch_.size(); ++j)
      if (ch_[i].used && ch_[j].used && std::fabs(carrierOf(ch_[i]) - carrierOf(ch_[j])) < 0.5 * baud_)
        (ch_[i].seconds >= ch_[j].seconds ? ch_[j] : ch_[i]).used = false;
}

void PskSkimmer::scan(const std::vector<float>& db, double binHz) {
  if (ch_.empty() || db.empty() || binHz <= 0) return;
  if (avg_.size() != db.size()) { avg_.assign(db.size(), 0.f); frames_ = 0; }
  for (size_t k = 0; k < db.size(); ++k) avg_[k] += std::pow(10.f, db[k] / 10.f);
  ++frames_;
  if (sinceSearch_ < kSearchSeconds) return;
  sinceSearch_ = 0;
  for (auto& v : avg_) v /= static_cast<float>(frames_);
  search(binHz);
  std::fill(avg_.begin(), avg_.end(), 0.f);
  frames_ = 0;
}

void PskSkimmer::search(double binHz) {
  const long last = static_cast<long>(avg_.size()) - 1;
  const long k0 = std::clamp(static_cast<long>(std::ceil(lo_ / binHz)), 0L, last);
  const long k1 = std::clamp(static_cast<long>(std::floor(hi_ / binHz)), 0L, last);
  if (k1 - k0 < 8) return;
  // The noise: the lower third of the bins in the range.
  std::vector<float> sorted(avg_.begin() + k0, avg_.begin() + k1 + 1);
  auto third = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 3);
  std::nth_element(sorted.begin(), third, sorted.end());
  const float noise = std::max(*third, 1e-20f);
  // The power in a window one symbol rate wide, bin by bin.
  const long half = std::max(1L, static_cast<long>(std::lround(0.5 * baud_ / binHz)));
  std::vector<float> hump(avg_.size(), 0.f);
  for (long k = k0 + half; k + half <= k1; ++k) {
    float s = 0;
    for (long j = k - half; j <= k + half; ++j) s += avg_[j];
    hump[k] = s / static_cast<float>(2 * half + 1);
  }
  const float need = noise * static_cast<float>(std::pow(10.0, kHumpDb / 10.0));
  std::vector<long> peaks;
  for (long k = k0 + half; k + half <= k1; ++k) {
    if (hump[k] < need) continue;
    bool top = true;
    for (long j = std::max(k0, k - 2 * half); j <= std::min(k1, k + 2 * half) && top; ++j)
      if (hump[j] > hump[k] || (hump[j] == hump[k] && j < k)) top = false;
    if (top) peaks.push_back(k);
  }
  std::sort(peaks.begin(), peaks.end(), [&](long a, long b) { return hump[a] > hump[b]; });   // the strongest first
  for (long k : peaks) {
    const double hz = signalCenterNear(avg_, binHz, k * binHz, noise, baud_);
    bool taken = false;
    Channel* spare = nullptr;
    for (auto& c : ch_) {
      if (!c.used) { if (!spare) spare = &c; continue; }
      if (std::fabs(carrierOf(c) - hz) < kMinSpacing * baud_) taken = true;
    }
    if (taken) continue;
    if (!spare) return;
    PskConfig cfg;
    cfg.sampleRate = fs_;
    cfg.baud = baud_;
    cfg.qpsk = qpsk_;
    cfg.reverse = reverse_;
    cfg.carrierHz = hz;
    cfg.afcRangeHz = 0.4 * baud_;
    spare->demod.configure(cfg);
    spare->demod.reset();
    spare->pending.clear();
    spare->seconds = spare->quiet = 0;
    spare->used = true;
  }
}

void PskSkimmer::collect(const std::function<void(double, float, const std::string&)>& fn) {
  for (auto& c : ch_) {
    if (c.pending.empty()) continue;
    if (c.used) fn(carrierOf(c), c.demod.status().quality, c.pending);
    c.pending.clear();
  }
}

}  // namespace gtty
