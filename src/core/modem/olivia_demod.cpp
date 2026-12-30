// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/olivia_demod.h"

#include <algorithm>
#include <cmath>

namespace gtty {

namespace {
constexpr double kTwoPi = 2.0 * M_PI;
constexpr float kMetricLeak = 0.4f;     // the average covers the last two or three blocks
// What a block of noise scores: 2.76 on average, spread by 0.425 over the square root of
// the characters in a block (measured; the spread of the averaged score is half that).
// Contestia's blocks of 32 score 2.60 on average, spread by 0.48 over the same.
// The thresholds below are in these standard deviations above the noise average.
constexpr float kNoiseScore = 2.76f;
constexpr float kNoiseSpread = 0.425f;
constexpr float kNoiseScore32 = 2.60f;
constexpr float kNoiseSpread32 = 0.48f;
// The averaged score a candidate needs to be taken for a signal, with the squelch off and
// with it fully up. There are thousands of candidates, all day: seven of the averaged
// score's own deviations keep noise out.
constexpr float kLockMin = 3.5f;
constexpr float kLockMax = 15.0f;
// The average alone can be carried over the threshold by a block or two of noise that
// happen to score very high: a block's score has a long tail (one in a hundred is three
// deviations up), longer the fewer characters a block has. A signal is there block after
// block: the candidate's last three must each have scored this. Measured on eight hours of
// noise with the squelch off, Olivia 4/125 then prints 9 stray blocks where it printed 49,
// and 8/250 none where it printed 10; a signal at the limit (-16 dB in 3 kHz for 4/125)
// loses nothing. Three blocks are what the full hold keeps back, so none of the text is
// lost. With less hold there are fewer blocks to wait for without losing the start of a
// transmission, so the rule asks for as many as are held plus one: less delay, more strays.
constexpr float kConfirmScore = 2.0f;
constexpr float kSwitchRatio = 1.2f;    // another candidate takes over when it is this much better
// A block of the signal found is printed when it scores at least this by itself: the
// blocks before the signal began and after it ended are noise, and one in forty of those
// gets through. Two blocks in a row below kGoneScore and the signal is taken to have ended.
constexpr float kPrintScore = 2.0f;
constexpr float kGoneScore = 1.5f;
// What has come in of a block when the receiver is cut off is read if it is half a block
// or more, and printed if it scores this.
constexpr float kPartialScore = 3.0f;
constexpr float kToneDecay = 0.985f;    // of the tone display, per spectrum: about a second in 8/250
constexpr float kFullScore = 20.0f;     // shown as full quality
}  // namespace

OliviaDemod::OliviaDemod(const OliviaConfig& c) : cfg_(c) {
  design();
  reset();
}

void OliviaDemod::configure(const OliviaConfig& c) {
  const bool redesign = c.sampleRate != cfg_.sampleRate || c.tones != cfg_.tones || c.bandwidthHz != cfg_.bandwidthHz ||
                        c.afc != cfg_.afc || c.searchHz != cfg_.searchHz || c.contestia != cfg_.contestia ||
                        c.reverse != cfg_.reverse || c.holdBlocks != cfg_.holdBlocks;
  const bool moved = c.centerHz != cfg_.centerHz;
  cfg_ = c;
  if (redesign) { design(); reset(); }
  else if (moved) reset();   // another signal: nothing learned on the old one applies
}

void OliviaDemod::design() {
  params_.tones = cfg_.tones;
  params_.bandwidthHz = cfg_.bandwidthHz;
  params_.contestia = cfg_.contestia;
  block_ = params_.blockSymbols();
  hold_ = std::clamp(cfg_.holdBlocks, 0, kMaxHoldBlocks);
  bits_ = std::clamp(params_.bitsPerSymbol(), 1, olivia::kMaxBitsPerSymbol);
  noiseScore_ = cfg_.contestia ? kNoiseScore32 : kNoiseScore;
  spread_ = (cfg_.contestia ? kNoiseSpread32 : kNoiseSpread) / std::sqrt(static_cast<float>(bits_));
  const int tones = 1 << bits_;
  // Four times the bandwidth where the sample rate divides that way, twice otherwise
  // (2 kHz at 12 kHz). That leaves room either side of the band to search in.
  int over = 4;
  double d = cfg_.sampleRate / (over * params_.bandwidthHz);
  if (d < 1 || std::fabs(d - std::round(d)) > 1e-6) {
    over = 2;
    d = cfg_.sampleRate / (over * params_.bandwidthHz);
  }
  decim_ = std::max(1, static_cast<int>(std::lround(d)));
  symLen_ = over * tones;
  fftLen_ = 2 * symLen_;
  step_ = symLen_ / kSlices;

  // Low-pass at half the decimated rate: a Blackman-windowed sinc, 24 decimated samples long.
  const int n = 24 * decim_ + 1;
  taps_.assign(n, 0.f);
  const double fc = 0.5 / decim_;
  double sum = 0;
  for (int i = 0; i < n; ++i) {
    const double t = i - (n - 1) / 2.0;
    const double sinc = std::fabs(t) < 1e-9 ? fc : std::sin(M_PI * fc * t) / (M_PI * t);
    const double x = kTwoPi * i / (n - 1);
    const double w = 0.42 - 0.5 * std::cos(x) + 0.08 * std::cos(2 * x);
    taps_[i] = static_cast<float>(sinc * w);
    sum += taps_[i];
  }
  for (auto& t : taps_) t = static_cast<float>(t / sum);
  delay_.assign(n, cf{});

  ring_.assign(fftLen_, cf{});
  work_.assign(fftLen_, cf{});
  power_.assign(fftLen_, 0.f);
  window_.resize(fftLen_);
  for (int i = 0; i < fftLen_; ++i) window_[i] = static_cast<float>(0.5 - 0.5 * std::cos(kTwoPi * i / fftLen_));
  twiddle_.resize(fftLen_ / 2);
  for (int i = 0; i < fftLen_ / 2; ++i)
    twiddle_[i] = cf(static_cast<float>(std::cos(kTwoPi * i / fftLen_)), static_cast<float>(-std::sin(kTwoPi * i / fftLen_)));
  bitrev_.resize(fftLen_);
  int log2n = 0;
  while ((1 << log2n) < fftLen_) ++log2n;
  for (int i = 0; i < fftLen_; ++i) {
    int r = 0;
    for (int b = 0; b < log2n; ++b)
      if (i & (1 << b)) r |= 1 << (log2n - 1 - b);
    bitrev_[i] = r;
  }
  toneBits_.resize(tones);
  for (int k = 0; k < tones; ++k) toneBits_[k] = static_cast<uint8_t>(olivia::grayInverse(static_cast<unsigned>(k)));

  // Offsets in bins of half a tone spacing. The decimation filter passes the band and
  // this much either side of it.
  const int maxMargin = over == 4 ? tones : tones / 2;
  const double search = cfg_.searchHz < 0 ? params_.bandwidthHz / 4.0 : cfg_.searchHz;
  margin_ = cfg_.afc ? std::clamp(static_cast<int>(std::lround(search / (params_.baud() / 2))), 0, maxMargin) : 0;
  offsets_ = 2 * margin_ + 1;
  soft_.assign(static_cast<size_t>(offsets_) * kSlices * block_ * bits_, 0.f);
  metric_.assign(static_cast<size_t>(offsets_) * kSlices * block_, 0.f);
  held_.assign(metric_.size() * (hold_ + 1), olivia::BlockResult{});
  run_.assign(metric_.size(), 0);
  toneLevel_.assign(static_cast<size_t>(2 * tones - 1 + 4 * kToneMargin), 0.f);
}

void OliviaDemod::reset() {
  std::fill(delay_.begin(), delay_.end(), cf{});
  std::fill(ring_.begin(), ring_.end(), cf{});
  pos_ = ringPos_ = 0;
  count_ = sinceSlice_ = 0;
  std::fill(soft_.begin(), soft_.end(), 0.f);
  std::fill(std::begin(symCount_), std::end(symCount_), 0u);
  tick_ = 0;
  level_ = 0;
  std::fill(toneLevel_.begin(), toneLevel_.end(), 0.f);
  resetAfc();
}

void OliviaDemod::resetAfc() {
  std::fill(metric_.begin(), metric_.end(), noiseScore_);
  std::fill(held_.begin(), held_.end(), olivia::BlockResult{});
  std::fill(run_.begin(), run_.end(), 0);
  locked_ = false;
  seenEnd_ = false;
  sound_ = 0;
}

// A score in standard deviations of a noise block's above the noise average.
float OliviaDemod::deviations(float score) const { return (score - noiseScore_) / spread_; }

float OliviaDemod::lockThreshold() const {
  return kLockMin + std::clamp(cfg_.squelch, 0.f, 1.f) * (kLockMax - kLockMin);
}

void OliviaDemod::process(const float* in, size_t n) {
  const size_t nt = delay_.size();
  for (size_t i = 0; i < n; ++i) {
    phase_ += kTwoPi * cfg_.centerHz / cfg_.sampleRate;
    if (phase_ > kTwoPi) phase_ -= kTwoPi;
    delay_[pos_] = cf(static_cast<float>(in[i] * std::cos(phase_)), static_cast<float>(-in[i] * std::sin(phase_)));
    pos_ = (pos_ + 1) % nt;
    if (++count_ < decim_) continue;
    count_ = 0;
    cf acc{};
    size_t k = pos_;   // oldest sample
    for (size_t t = 0; t < nt; ++t) {
      acc += delay_[k] * taps_[t];
      if (++k == nt) k = 0;
    }
    decimated(acc);
  }
}

void OliviaDemod::decimated(cf z) {
  ring_[ringPos_] = z;
  ringPos_ = (ringPos_ + 1) % ring_.size();
  if (++sinceSlice_ < step_) return;
  sinceSlice_ = 0;
  slice();
}

void OliviaDemod::fft(std::vector<cf>& a) const {
  const int n = fftLen_;
  for (int i = 0; i < n; ++i)
    if (bitrev_[i] > i) std::swap(a[i], a[bitrev_[i]]);
  for (int len = 2; len <= n; len *= 2) {
    const int half = len / 2, stride = n / len;
    for (int base = 0; base < n; base += len)
      for (int k = 0; k < half; ++k) {
        const cf t = a[base + k + half] * twiddle_[k * stride];
        a[base + k + half] = a[base + k] - t;
        a[base + k] += t;
      }
  }
}

// One soft value per bit of the symbol: the tones whose symbol has the bit clear against
// those that have it set, by the square of their power, which lets the strongest tone
// decide unless another comes close. Positive for a 0.
void OliviaDemod::softBits(int offset, float* out) const {
  const int tones = 1 << bits_;
  float sum[olivia::kMaxBitsPerSymbol] = {};
  float total = 0;
  const int first = fftLen_ / 2 - (tones - 1) + offset;   // the bin of the lowest tone
  for (int k = 0; k < tones; ++k) {
    const float p = power_[first + 2 * (cfg_.reverse ? tones - 1 - k : k)];   // on the lower sideband the highest tone is the first
    const float w = p * p;
    total += w;
    const unsigned sym = toneBits_[k];
    for (int b = 0; b < bits_; ++b) sum[b] += (sym >> b) & 1u ? -w : w;
  }
  for (int b = 0; b < bits_; ++b) out[b] = total > 0 ? sum[b] / total : 0.f;
}

void OliviaDemod::slice() {
  // The spectrum of the last two symbol periods, the centre of the band in the middle.
  const size_t len = ring_.size();
  for (size_t i = 0; i < len; ++i) work_[i] = ring_[(ringPos_ + i) % len] * window_[i];
  fft(work_);
  const int half = fftLen_ / 2;
  float inBand = 0;
  for (int b = 0; b < fftLen_; ++b) power_[(b + half) % fftLen_] = std::norm(work_[b]);
  const int tones = 1 << bits_;
  for (int k = 0; k < tones; ++k) inBand += power_[half - (tones - 1) + 2 * k];
  level_ += 0.02f * (std::sqrt(inBand) / (0.5f * fftLen_) - level_);
  const int lowest = half - (tones - 1) - 2 * kToneMargin;
  for (size_t i = 0; i < toneLevel_.size(); ++i) {
    const int bin = lowest + static_cast<int>(i);
    // What stands out of its two neighbours: a tone is in one place, and the window spreads
    // a quarter of its power into the places beside it, which would fill the display.
    auto at = [&](int b) { return b >= 0 && b < fftLen_ ? power_[b] : 0.f; };
    const float peak = std::max(0.f, at(bin) - 0.5f * (at(bin - 1) + at(bin + 1)));
    toneLevel_[i] += (1.f - kToneDecay) * (peak - toneLevel_[i]);
  }

  // This timing's next symbol, at every offset: its soft bits, and the block that ends with it.
  const int sl = static_cast<int>(tick_ % kSlices);
  const int phase = static_cast<int>(symCount_[sl] % block_);
  const uint32_t blockNo = symCount_[sl] / block_;
  const int slot = static_cast<int>(blockNo % (hold_ + 1));
  const int start = (phase + 1) % block_;
  for (int off = 0; off < offsets_; ++off) {
    float* soft = &soft_[(static_cast<size_t>(off) * kSlices + sl) * block_ * bits_];
    softBits(off - margin_, soft + phase * bits_);
    const size_t c = candidate(off, sl, phase);
    olivia::BlockResult& r = held_[c * (hold_ + 1) + slot];
    olivia::decodeBlock(soft, start, bits_, r, cfg_.contestia);
    metric_[c] += kMetricLeak * (r.score - metric_[c]);
    run_[c] = deviations(r.score) >= kConfirmScore ? static_cast<uint8_t>(std::min(run_[c] + 1, 255)) : 0;
  }
  ++symCount_[sl];

  // The best candidate, if it is a signal at all; the one in use gives way to a clearly
  // better one. It is not dropped when its average sinks: its last blocks are still held
  // back and have to be printed. It goes when its blocks say the signal has ended (below).
  size_t best = 0;
  for (size_t i = 1; i < metric_.size(); ++i)
    if (metric_[i] > metric_[best]) best = i;
  if (deviations(metric_[best]) >= lockThreshold() &&
      run_[best] >= hold_ + 1 &&
      (!locked_ || deviations(metric_[best]) > kSwitchRatio * deviations(metric_[lock_]))) {
    if (!locked_) lastScore_ = kFullScore;
    locked_ = true;
    lock_ = best;
  }
  if (locked_) blockEnd();
  ++tick_;
}

// The timing of the candidate in use: which of the spectra in a symbol, and the symbol of
// the ring its blocks end on.
void OliviaDemod::lockedTiming(int& sl, int64_t& phase) const {
  sl = static_cast<int>(lock_ / block_ % kSlices);
  phase = static_cast<int64_t>(lock_ % block_);
}

// The latest block end of the candidate in use, if it has not been dealt with: print the
// block from two blocks before it. Each block end is taken once, whenever it is noticed.
// The candidate may have changed since, to one whose block ended a moment ago (its held
// blocks stand until its next one) or will end in a moment (then this is not a new block:
// a neighbouring timing of the same signal ends its blocks within a symbol of the old one).
void OliviaDemod::blockEnd() {
  int sl;
  int64_t phase;
  lockedTiming(sl, phase);
  const int64_t done = symCount_[sl];   // symbols this timing has had
  if (done <= phase) return;
  const int64_t last = done - 1 - ((done - 1 - phase) % block_);   // the symbol its latest block ended on
  const uint64_t at = static_cast<uint64_t>(last) * kSlices + sl;  // and when that was
  const uint64_t halfBlock = static_cast<uint64_t>(kSlices) * block_ / 2;
  if (seenEnd_ && at <= lastEnd_ + halfBlock) return;
  seenEnd_ = true;
  lastEnd_ = at;

  const int slot = static_cast<int>(last / block_ % (hold_ + 1));
  const olivia::BlockResult* blocks = &held_[lock_ * (hold_ + 1)];
  print(blocks[(slot + 1) % (hold_ + 1)], kPrintScore);
  // Over: what the average still remembers of the signal must not hold on to the noise after it.
  const float now = deviations(blocks[slot].score);
  if (now < kGoneScore && lastScore_ < kGoneScore) {
    locked_ = false;
    std::fill(metric_.begin(), metric_.end(), noiseScore_);
  }
  lastScore_ = now;
}

bool OliviaDemod::print(const olivia::BlockResult& block, float needed) {
  if (deviations(block.score) < needed) return false;
  for (int i = 0; i < bits_; ++i) {
    if (block.chars[i] <= 7) continue;   // NUL fills a short block; nothing below BS is text
    ++chars_;
    if (onChar) onChar(static_cast<char>(block.chars[i]));
  }
  return true;
}

void OliviaDemod::finish() {
  if (locked_) {
    int sl;
    int64_t phase;
    lockedTiming(sl, phase);
    const int64_t done = symCount_[sl];
    if (done > phase) {
      // The candidate's latest block and the ones before it, oldest first; the oldest of
      // all went out when the latest ended.
      const int64_t last = done - 1 - ((done - 1 - phase) % block_);
      const int slot = static_cast<int>(last / block_ % (hold_ + 1));
      const olivia::BlockResult* blocks = &held_[lock_ * (hold_ + 1)];
      for (int back = hold_ - 1; back >= 0; --back) print(blocks[(slot + hold_ + 1 - back) % (hold_ + 1)], kPrintScore);
      // The block being received: its symbols so far, the rest unknown. The code is
      // redundant enough to give the text from half a block, when the signal is clear.
      const int have = static_cast<int>(done - 1 - last);
      if (have >= block_ / 2) {
        const size_t row = static_cast<size_t>(block_) * bits_;
        std::vector<float> part(soft_.begin() + static_cast<long>(lock_ / block_ * row),
                                soft_.begin() + static_cast<long>(lock_ / block_ * row + row));
        const int start = static_cast<int>((phase + 1) % block_);
        for (int i = have; i < block_; ++i)
          std::fill_n(part.begin() + static_cast<long>(((start + i) % block_) * bits_), bits_, 0.f);
        olivia::BlockResult r;
        olivia::decodeBlock(part.data(), start, bits_, r, cfg_.contestia);
        print(r, kPartialScore);
      }
    }
  }
  resetAfc();
}

void OliviaDemod::toneLevels(std::vector<float>& out) const {
  out = toneLevel_;
  if (out.empty()) return;
  // Above what the emptiest quarter of the places hold, which is the noise: on noise alone
  // every place holds about as much, and a display scaled to its strongest would be full.
  std::vector<float> sorted = out;
  std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 4), sorted.end());
  const float floor = sorted[sorted.size() / 4];
  float top = 0;
  for (float v : out) top = std::max(top, v);
  const float span = std::max(top - floor, 3.f * floor);
  for (float& v : out) v = span > 0 ? std::clamp((v - floor) / span, 0.f, 1.f) : 0.f;
}

DemodStatus OliviaDemod::status() const {
  DemodStatus s;
  if (locked_) {
    const int off = static_cast<int>(lock_ / (static_cast<size_t>(kSlices) * block_)) - margin_;
    s.afcOffsetHz = off * params_.baud() / 2;
    s.quality = std::clamp(deviations(metric_[lock_]) / kFullScore, 0.f, 1.f);
  }
  s.markLevel = std::min(1.f, level_ * 4.f);
  s.squelched = !locked_;
  s.chars = chars_;
  return s;
}

}  // namespace gtty
