#include "core/modem/psk_demod.h"

#include <algorithm>
#include <cmath>

#include "core/modem/varicode.h"

namespace gtty {

namespace {
constexpr double kTwoPi = 2.0 * M_PI;
constexpr float kSyncLeak = 0.1f;      // envelope average: about 10 symbols
constexpr double kSyncGain = 0.04;     // fraction of the timing error corrected per symbol
constexpr float kQualityLeak = 0.05f;  // about 20 symbols
constexpr double kAfcGain = 0.05;      // fraction of the frequency error corrected per symbol
constexpr float kAfcMinQuality = 0.2f; // below this the phase steps are noise: hold the frequency
}  // namespace

PskDemod::PskDemod(const PskConfig& c) : cfg_(c) {
  design();
  reset();
}

void PskDemod::configure(const PskConfig& c) {
  const bool redesign = c.sampleRate != cfg_.sampleRate || c.baud != cfg_.baud;
  const bool moved = c.carrierHz != cfg_.carrierHz;
  cfg_ = c;
  if (redesign) { design(); reset(); }
  else if (moved) reset();   // another signal: nothing learned on the old one applies
  afcOffset_ = std::clamp(afcOffset_, -cfg_.afcRangeHz, cfg_.afcRangeHz);
}

void PskDemod::design() {
  decim_ = std::max(1, static_cast<int>(std::lround(cfg_.sampleRate / (cfg_.baud * kSps))));
  baud_ = cfg_.sampleRate / (decim_ * kSps);
  // Stage 1: Hann-windowed sinc, cut off at 2.56 times the symbol rate (80 Hz in PSK31),
  // eight decimated samples long.
  const int n1 = decim_ * 8;
  taps1_.assign(n1, 0.f);
  const double fc = 2.56 * baud_ / cfg_.sampleRate;
  double sum = 0;
  for (int i = 0; i < n1; ++i) {
    const double t = i - (n1 - 1) / 2.0;
    const double sinc = std::fabs(t) < 1e-9 ? 2.0 * fc : std::sin(kTwoPi * fc * t) / (M_PI * t);
    const double w = 0.5 - 0.5 * std::cos(kTwoPi * (i + 0.5) / n1);
    taps1_[i] = static_cast<float>(sinc * w);
    sum += taps1_[i];
  }
  for (auto& t : taps1_) t = static_cast<float>(t / sum);
  delay1_.assign(n1, cf{});
  // Stage 2: the transmitted pulse is a raised cosine two symbols long; the filter is a
  // shorter one, which gives up a little noise rejection for less smearing between symbols.
  const int n2 = kSps * 3 / 2;
  taps2_.assign(n2, 0.f);
  sum = 0;
  for (int i = 0; i < n2; ++i) {
    taps2_[i] = static_cast<float>(0.5 - 0.5 * std::cos(kTwoPi * (i + 0.5) / n2));
    sum += taps2_[i];
  }
  for (auto& t : taps2_) t = static_cast<float>(t / sum);
  delay2_.assign(n2, cf{});
}

void PskDemod::reset() {
  std::fill(delay1_.begin(), delay1_.end(), cf{});
  std::fill(delay2_.begin(), delay2_.end(), cf{});
  pos1_ = pos2_ = 0;
  count1_ = 0;
  std::fill(std::begin(sync_), std::end(sync_), 0.f);
  bitClk_ = 0;
  prev_ = cf{};
  shreg_ = 0;
  qual_ = cf{};
  quality_ = 0;
  level_ = 0;
  squelched_ = false;
  afcOffset_ = 0;
  scope_.clear();
}

void PskDemod::resetAfc() { afcOffset_ = 0; }

void PskDemod::process(const float* in, size_t n) {
  const size_t n1 = delay1_.size();
  for (size_t i = 0; i < n; ++i) {
    phase_ += kTwoPi * (cfg_.carrierHz + afcOffset_) / cfg_.sampleRate;
    if (phase_ > kTwoPi) phase_ -= kTwoPi;
    delay1_[pos1_] = cf(static_cast<float>(in[i] * std::cos(phase_)), static_cast<float>(-in[i] * std::sin(phase_)));
    pos1_ = (pos1_ + 1) % n1;
    if (++count1_ < decim_) continue;
    count1_ = 0;
    cf acc{};
    size_t k = pos1_;   // oldest sample
    for (size_t t = 0; t < n1; ++t) {
      acc += delay1_[k] * taps1_[t];
      if (++k == n1) k = 0;
    }
    decimated(acc);
  }
}

void PskDemod::decimated(cf x) {
  const size_t n2 = delay2_.size();
  delay2_[pos2_] = x;
  pos2_ = (pos2_ + 1) % n2;
  cf z{};
  size_t k = pos2_;
  for (size_t t = 0; t < n2; ++t) {
    z += delay2_[k] * taps2_[t];
    if (++k == n2) k = 0;
  }
  // The envelope is highest at the symbol instants and dips between them wherever the
  // phase reverses. Its fundamental over the symbol period gives where the peak sits on
  // the clock; the clock is steered until that is at its wrap, where symbols are taken.
  const int idx = std::clamp(static_cast<int>(bitClk_), 0, kSps - 1);
  sync_[idx] += kSyncLeak * (std::abs(z) - sync_[idx]);
  bitClk_ += 1.0;
  if (bitClk_ < kSps) return;
  bitClk_ -= kSps;
  double re = 0, im = 0, total = 0;
  for (int i = 0; i < kSps; ++i) {
    re += sync_[i] * std::cos(kTwoPi * i / kSps);
    im -= sync_[i] * std::sin(kTwoPi * i / kSps);
    total += sync_[i];
  }
  if (std::hypot(re, im) > 0.02 * total) {   // a steady carrier has no dips and says nothing
    const double peak = -std::atan2(im, re) * kSps / kTwoPi;   // -8..8 samples after the wrap
    bitClk_ -= kSyncGain * peak;   // may go a little below zero: the next symbol then comes later
  }
  symbol(z);
}

void PskDemod::symbol(cf z) {
  const cf d = z * std::conj(prev_);
  prev_ = z;
  const float mag = std::abs(z);
  level_ += 0.05f * (mag - level_);
  if (std::abs(d) <= 0) return;
  const double phi = std::arg(d);
  const bool bit = d.real() > 0;   // no reversal

  qual_ += kQualityLeak * (cf(static_cast<float>(std::cos(2 * phi)), static_cast<float>(std::sin(2 * phi))) - qual_);
  quality_ = std::min(1.f, std::norm(qual_));
  squelched_ = cfg_.squelch > 0 && quality_ < cfg_.squelch;

  if (cfg_.afc && quality_ >= kAfcMinQuality) {
    double err = bit ? phi : (phi > 0 ? phi - M_PI : phi + M_PI);   // -pi/2..pi/2
    afcOffset_ += kAfcGain * err * baud_ / kTwoPi;
    afcOffset_ = std::clamp(afcOffset_, -cfg_.afcRangeHz, cfg_.afcRangeHz);
  }

  const float len = level_ > 0 ? std::min(1.f, mag / (1.25f * level_)) : 0.f;
  scope_.push_back({static_cast<float>(len * std::sin(phi)), static_cast<float>(len * std::cos(phi))});
  if (scope_.size() > 256) scope_.erase(scope_.begin(), scope_.begin() + 128);

  shreg_ = (shreg_ << 1) | (bit ? 1u : 0u);
  if ((shreg_ & 3u) != 0) return;
  const int c = varicode::decode(shreg_ >> 2);
  shreg_ = 0;
  if (c < 0 || squelched_) return;
  ++chars_;
  if (onChar) onChar(static_cast<char>(c));
}

DemodStatus PskDemod::status() const {
  DemodStatus s;
  s.afcOffsetHz = afcOffset_;
  s.quality = quality_;
  s.markLevel = std::min(1.f, level_ * 4.f);
  s.squelched = squelched_;
  s.chars = chars_;
  return s;
}

void PskDemod::takeScope(std::vector<ScopePoint>& out) {
  out.insert(out.end(), scope_.begin(), scope_.end());
  scope_.clear();
}

}  // namespace gtty
