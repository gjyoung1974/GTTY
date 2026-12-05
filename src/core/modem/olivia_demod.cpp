#include "core/modem/olivia_demod.h"

#include <algorithm>
#include <cmath>

namespace gtty {

namespace {
constexpr double kTwoPi = 2.0 * M_PI;
constexpr float kMetricLeak = 0.4f;     // the average covers the last two or three blocks
// What a block of noise scores: 2.76 on average, spread by 0.425 over the square root of
// the characters in a block (measured; the spread of the averaged score is half that).
// The thresholds below are in these standard deviations above the noise average.
constexpr float kNoiseScore = 2.76f;
constexpr float kNoiseSpread = 0.425f;
// The averaged score a candidate needs to be taken for a signal, with the squelch off and
// with it fully up. There are thousands of candidates, all day: seven of the averaged
// score's own deviations keep noise out.
constexpr float kLockMin = 3.5f;
constexpr float kLockMax = 15.0f;
constexpr float kSwitchRatio = 1.2f;    // another candidate takes over when it is this much better
// A block of the signal found is printed when it scores at least this by itself: the
// blocks before the signal began and after it ended are noise, and one in forty of those
// gets through. Two blocks in a row below kGoneScore and the signal is taken to have ended.
constexpr float kPrintScore = 2.0f;
constexpr float kGoneScore = 1.5f;
constexpr float kFullScore = 20.0f;     // shown as full quality
}  // namespace

OliviaDemod::OliviaDemod(const OliviaConfig& c) : cfg_(c) {
  design();
  reset();
}

void OliviaDemod::configure(const OliviaConfig& c) {
  const bool redesign = c.sampleRate != cfg_.sampleRate || c.tones != cfg_.tones || c.bandwidthHz != cfg_.bandwidthHz ||
                        c.afc != cfg_.afc || c.searchHz != cfg_.searchHz;
  const bool moved = c.centerHz != cfg_.centerHz;
  cfg_ = c;
  if (redesign) { design(); reset(); }
  else if (moved) reset();   // another signal: nothing learned on the old one applies
}

void OliviaDemod::design() {
  params_.tones = cfg_.tones;
  params_.bandwidthHz = cfg_.bandwidthHz;
  bits_ = std::clamp(params_.bitsPerSymbol(), 1, olivia::kMaxBitsPerSymbol);
  spread_ = kNoiseSpread / std::sqrt(static_cast<float>(bits_));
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
  soft_.assign(static_cast<size_t>(offsets_) * kSlices * olivia::kBlockSymbols * bits_, 0.f);
  metric_.assign(static_cast<size_t>(offsets_) * kSlices * olivia::kBlockSymbols, 0.f);
  held_.assign(metric_.size() * (kHoldBlocks + 1), olivia::BlockResult{});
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
  resetAfc();
}

void OliviaDemod::resetAfc() {
  std::fill(metric_.begin(), metric_.end(), kNoiseScore);
  std::fill(held_.begin(), held_.end(), olivia::BlockResult{});
  locked_ = false;
  seenEnd_ = false;
}

// A score in standard deviations of a noise block's above the noise average.
float OliviaDemod::deviations(float score) const { return (score - kNoiseScore) / spread_; }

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
    const float p = power_[first + 2 * k];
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

  // This timing's next symbol, at every offset: its soft bits, and the block that ends with it.
  const int sl = static_cast<int>(tick_ % kSlices);
  const int phase = static_cast<int>(symCount_[sl] % olivia::kBlockSymbols);
  const uint32_t blockNo = symCount_[sl] / olivia::kBlockSymbols;
  const int slot = static_cast<int>(blockNo % (kHoldBlocks + 1));
  const int start = (phase + 1) % olivia::kBlockSymbols;
  for (int off = 0; off < offsets_; ++off) {
    float* soft = &soft_[(static_cast<size_t>(off) * kSlices + sl) * olivia::kBlockSymbols * bits_];
    softBits(off - margin_, soft + phase * bits_);
    const size_t c = candidate(off, sl, phase);
    olivia::BlockResult& r = held_[c * (kHoldBlocks + 1) + slot];
    olivia::decodeBlock(soft, start, bits_, r);
    metric_[c] += kMetricLeak * (r.score - metric_[c]);
  }
  ++symCount_[sl];

  // The best candidate, if it is a signal at all; the one in use gives way to a clearly
  // better one. It is not dropped when its average sinks: its last blocks are still held
  // back and have to be printed. It goes when its blocks say the signal has ended (below).
  size_t best = 0;
  for (size_t i = 1; i < metric_.size(); ++i)
    if (metric_[i] > metric_[best]) best = i;
  if (deviations(metric_[best]) >= lockThreshold() &&
      (!locked_ || deviations(metric_[best]) > kSwitchRatio * deviations(metric_[lock_]))) {
    locked_ = true;
    lock_ = best;
  }
  if (locked_) blockEnd();
  ++tick_;
}

// The latest block end of the candidate in use, if it has not been dealt with: print the
// block from two blocks before it. Each block end is taken once, whenever it is noticed.
// The candidate may have changed since, to one whose block ended a moment ago (its held
// blocks stand until its next one) or will end in a moment (then this is not a new block:
// a neighbouring timing of the same signal ends its blocks within a symbol of the old one).
void OliviaDemod::blockEnd() {
  const int sl = static_cast<int>(lock_ / olivia::kBlockSymbols % kSlices);
  const int64_t phase = static_cast<int64_t>(lock_ % olivia::kBlockSymbols);
  const int64_t done = symCount_[sl];   // symbols this timing has had
  if (done <= phase) return;
  const int64_t last = done - 1 - ((done - 1 - phase) % olivia::kBlockSymbols);   // the symbol its latest block ended on
  const uint64_t at = static_cast<uint64_t>(last) * kSlices + sl;                 // and when that was
  const uint64_t halfBlock = kSlices * olivia::kBlockSymbols / 2;
  if (seenEnd_ && at <= lastEnd_ + halfBlock) return;
  seenEnd_ = true;
  lastEnd_ = at;

  const int slot = static_cast<int>(last / olivia::kBlockSymbols % (kHoldBlocks + 1));
  const olivia::BlockResult* blocks = &held_[lock_ * (kHoldBlocks + 1)];
  print(blocks[(slot + 1) % (kHoldBlocks + 1)]);
  // Over: what the average still remembers of the signal must not hold on to the noise after it.
  if (deviations(blocks[slot].score) < kGoneScore &&
      deviations(blocks[(slot + kHoldBlocks) % (kHoldBlocks + 1)].score) < kGoneScore) {
    locked_ = false;
    std::fill(metric_.begin(), metric_.end(), kNoiseScore);
  }
}

void OliviaDemod::print(const olivia::BlockResult& block) {
  if (deviations(block.score) < kPrintScore) return;
  for (int i = 0; i < bits_; ++i) {
    if (block.chars[i] <= 7) continue;   // NUL fills a short block; nothing below BS is text
    ++chars_;
    if (onChar) onChar(static_cast<char>(block.chars[i]));
  }
}

void OliviaDemod::finish() {
  if (locked_) {
    const int sl = static_cast<int>(lock_ / olivia::kBlockSymbols % kSlices);
    const int64_t phase = static_cast<int64_t>(lock_ % olivia::kBlockSymbols);
    const int64_t done = symCount_[sl];
    if (done > phase) {
      // The candidate's latest block and the ones before it, oldest first; the oldest of
      // all went out when the latest ended.
      const int64_t last = done - 1 - ((done - 1 - phase) % olivia::kBlockSymbols);
      const int slot = static_cast<int>(last / olivia::kBlockSymbols % (kHoldBlocks + 1));
      const olivia::BlockResult* blocks = &held_[lock_ * (kHoldBlocks + 1)];
      for (int back = kHoldBlocks - 1; back >= 0; --back) print(blocks[(slot + kHoldBlocks + 1 - back) % (kHoldBlocks + 1)]);
    }
  }
  resetAfc();
}

DemodStatus OliviaDemod::status() const {
  DemodStatus s;
  if (locked_) {
    const int off = static_cast<int>(lock_ / (kSlices * olivia::kBlockSymbols)) - margin_;
    s.afcOffsetHz = off * params_.baud() / 2;
    s.quality = std::clamp(deviations(metric_[lock_]) / kFullScore, 0.f, 1.f);
  }
  s.markLevel = std::min(1.f, level_ * 4.f);
  s.squelched = !locked_;
  s.chars = chars_;
  return s;
}

}  // namespace gtty
