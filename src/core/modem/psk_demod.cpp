// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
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

// DCD. The quality is the squared mean of some twenty unit vectors: 0.03 on noise on
// average and above 0.3 once in a day; a signal that can be read at all gives 0.4 and more.
constexpr int kDcdPreamble = 12;             // reversals in a row that open it,
constexpr float kDcdPreambleQuality = 0.15f; // when they are this steady
constexpr float kDcdOpenQuality = 0.3f;      // a signal met in the middle of a transmission
constexpr int kDcdPostamble = 16;            // symbols without a reversal: Varicode has at most ten
constexpr float kDcdCloseQuality = 0.12f;    // the signal has gone when the quality stays
constexpr int kDcdCloseSymbols = 8;          // under this for so many symbols

// QPSK has no end mark, and what its decoder makes of noise is as good a bit stream as any.
// It prints while a signal is there. Quarter turns smear into each other in the pulse
// filter and are twice as easily mistaken as half turns, so the quality of a QPSK signal
// is low: 0.65 clean, 0.3 at -5 dB in 3 kHz, 0.1 at -9 dB, where the decoder still reads
// most of it. Over twenty symbols that is not told from noise, so the DCD opens on an
// average over some sixty, and a signal under about -8 dB does not open it: that is the
// price of a quiet screen (PskConfig::dcd off prints everything). The slow average is
// slow to notice the end as well, so the DCD closes when the quick one has fallen well
// under it. The bits come out of the decoder 32 symbols late: the DCD is asked about the
// moment they went in, a preamble's length is allowed for at the start, and at the end
// the symbols that were noise already are taken back.
constexpr float kSlowLeak = 1.f / 64;
constexpr float kQpskOpenQuality = 0.08f;    // noise: 0.008 on average, above this twice a day
constexpr float kQpskCloseQuality = 0.04f;
constexpr float kQpskDrop = 0.125f;          // the quick average against the slow one
constexpr int kQpskLead = 16;
constexpr int kQpskTail = 28;

// IMD: measured over this many symbols once the station has idled that long, then again
// every quarter of it while it goes on idling.
constexpr int kImdSymbols = 32;
constexpr float kImdMinSnr = 10.f;    // the two tones over the noise between them and the products
constexpr float kImdMinRatio = 2.f;   // and the products over that noise, to be told from it

// The convolutional code of QPSK31: the encoder's last five bits, the newest lowest.
constexpr unsigned kPoly1 = 0x17, kPoly2 = 0x19;
inline unsigned encoded(unsigned sr) {
  return static_cast<unsigned>(__builtin_parity(sr & kPoly1)) | (static_cast<unsigned>(__builtin_parity(sr & kPoly2)) << 1);
}
}  // namespace

PskDemod::PskDemod(const PskConfig& c) : cfg_(c) {
  design();
  reset();
}

void PskDemod::configure(const PskConfig& c) {
  const bool redesign = c.sampleRate != cfg_.sampleRate || c.baud != cfg_.baud;
  const bool moved = c.carrierHz != cfg_.carrierHz || c.qpsk != cfg_.qpsk || c.reverse != cfg_.reverse;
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

  // The IMD is measured after stage 1, which passes the two tones of an idling signal
  // (half the symbol rate either side) better than the products (one and a half).
  imdRing_.assign(static_cast<size_t>(kImdSymbols) * kSps, cf{});
  auto gain = [&](double symbolRates) {
    std::complex<double> h{};
    for (int i = 0; i < n1; ++i) h += static_cast<double>(taps1_[i]) * std::polar(1.0, -kTwoPi * symbolRates * baud_ / cfg_.sampleRate * i);
    return std::norm(h);
  };
  imdGain_[0] = static_cast<float>(gain(0.5));
  imdGain_[1] = static_cast<float>(gain(1.5));
  imdGain_[2] = static_cast<float>(gain(1.0));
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
  std::fill(std::begin(metric_), std::end(metric_), 0.f);
  std::fill(std::begin(path_), std::end(path_), 0u);
  decided_ = 0;
  dcd_ = ended_ = false;
  open_ = !cfg_.dcd;
  gate_ = 0;
  slow_ = cf{};
  zeros_ = ones_ = lowRun_ = 0;
  std::fill(imdRing_.begin(), imdRing_.end(), cf{});
  imdPos_ = 0;
  sinceImd_ = 0;
  imdValid_ = false;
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
  imdRing_[imdPos_] = x;
  imdPos_ = (imdPos_ + 1) % imdRing_.size();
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
  // The phase steps sit on a half turn (BPSK) or a quarter turn (QPSK): how closely is
  // the quality, and how far off they are on average the frequency error.
  const int n = cfg_.qpsk ? 4 : 2;
  qual_ += kQualityLeak * (cf(static_cast<float>(std::cos(n * phi)), static_cast<float>(std::sin(n * phi))) - qual_);
  quality_ = std::min(1.f, std::norm(qual_));
  squelched_ = cfg_.squelch > 0 && quality_ < cfg_.squelch;

  if (cfg_.afc && quality_ >= kAfcMinQuality) {
    const double step = kTwoPi / n;
    const double err = phi - step * std::round(phi / step);   // -pi/n..pi/n
    afcOffset_ += kAfcGain * err * baud_ / kTwoPi;
    afcOffset_ = std::clamp(afcOffset_, -cfg_.afcRangeHz, cfg_.afcRangeHz);
  }

  const float len = level_ > 0 ? std::min(1.f, mag / (1.25f * level_)) : 0.f;
  scope_.push_back({static_cast<float>(len * std::sin(phi)), static_cast<float>(len * std::cos(phi))});
  if (scope_.size() > 256) scope_.erase(scope_.begin(), scope_.begin() + 128);

  if (cfg_.qpsk) {
    // The encoder's two bits by the quarter the phase turned: none 2, a quarter on 3, a
    // half 0, three quarters 1 on the upper sideband, where "on" is the carrier's phase
    // advancing (fldigi counts it the other way and so has 1 and 3 exchanged; on the air
    // it is the same). On the lower sideband a quarter on is a quarter back. A soft value
    // for each bit: the best of the steps that have it set against the best of those
    // that have it clear.
    const float c = len * static_cast<float>(std::cos(phi));
    const float sn = len * static_cast<float>(std::sin(cfg_.reverse ? -phi : phi));
    slow_ += kSlowLeak * (cf(static_cast<float>(std::cos(n * phi)), static_cast<float>(std::sin(n * phi))) - slow_);
    const float slow = std::norm(slow_);
    gate_ = (gate_ << 1) | (dcd_ ? 1u : 0u);
    if (!dcd_) {
      if (slow >= kQpskOpenQuality) {
        dcd_ = true;
        lowRun_ = 0;
        gate_ |= (1ull << kQpskLead) - 1;
      }
    } else {
      lowRun_ = quality_ < kQpskDrop * slow ? lowRun_ + 1 : 0;
      if (lowRun_ >= kDcdCloseSymbols || slow < kQpskCloseQuality) {
        dcd_ = false;
        gate_ &= ~((1ull << kQpskTail) - 1);
        slow_ = cf{};   // the next signal has to show itself anew
      }
    }
    viterbi(std::fabs(sn) - std::fabs(c), c + sn);
    return;
  }
  const bool bit = d.real() > 0;   // no reversal
  trackDcd(bit);
  open_ = !cfg_.dcd || dcd_;
  bitOut(bit);
}

// A soft value is positive for a 1.
void PskDemod::viterbi(float soft0, float soft1) {
  float next[kStates];
  uint64_t paths[kStates];
  for (int s = 0; s < kStates; ++s) {   // the state after this bit: the last four bits, this one lowest
    const unsigned bit = static_cast<unsigned>(s) & 1u;
    float best = -1e30f;
    int from = 0;
    for (unsigned old = 0; old < 2; ++old) {   // the bit that drops out of the state
      const unsigned before = (static_cast<unsigned>(s) >> 1) | (old << 3);
      const unsigned out = encoded((before << 1) | bit);
      const float m = metric_[before] + (out & 1u ? soft0 : -soft0) + (out & 2u ? soft1 : -soft1);
      if (m > best) { best = m; from = static_cast<int>(before); }
    }
    next[s] = best;
    paths[s] = (path_[from] << 1) | bit;
  }
  int top = 0;
  for (int s = 1; s < kStates; ++s)
    if (next[s] > next[top]) top = s;
  for (int s = 0; s < kStates; ++s) {
    metric_[s] = next[s] - next[top];   // kept from growing without bound
    path_[s] = paths[s];
  }
  if (decided_ < kTraceback) { ++decided_; return; }
  open_ = !cfg_.dcd || ((gate_ >> kTraceback) & 1u);
  bitOut((path_[top] >> kTraceback) & 1u);
}

void PskDemod::bitOut(bool bit) {
  shreg_ = (shreg_ << 1) | (bit ? 1u : 0u);
  if ((shreg_ & 3u) != 0) return;
  const int c = varicode::decode(shreg_ >> 2);
  shreg_ = 0;
  if (c < 0 || squelched_ || !open_) return;
  ++chars_;
  if (onChar) onChar(static_cast<char>(c));
}

void PskDemod::trackDcd(bool bit) {
  if (bit) { ++ones_; zeros_ = 0; }
  else { ++zeros_; ones_ = 0; }
  if (!dcd_) {
    // After a postamble the carrier is still there for a moment, and as steady as a signal
    // gets: it does not open the DCD again. The next preamble does, or a signal that comes
    // up after this one has gone.
    if (quality_ < kDcdCloseQuality) ended_ = false;
    if ((zeros_ >= kDcdPreamble && quality_ >= kDcdPreambleQuality) || (!ended_ && quality_ >= kDcdOpenQuality)) {
      dcd_ = true;
      ended_ = false;
      lowRun_ = 0;
    }
  } else {
    lowRun_ = quality_ < kDcdCloseQuality ? lowRun_ + 1 : 0;
    if (ones_ >= kDcdPostamble || lowRun_ >= kDcdCloseSymbols) {
      ended_ = ones_ >= kDcdPostamble;
      dcd_ = false;
      imdValid_ = false;
    }
  }
  // The other station idles: reversals and nothing else for as long as the measurement takes.
  if (zeros_ >= kImdSymbols + 2 && dcd_) {
    if (++sinceImd_ >= kImdSymbols / 4) { sinceImd_ = 0; measureImd(); }
  } else {
    sinceImd_ = kImdSymbols / 4;   // measure as soon as it has
  }
}

// The power at half and at one and a half symbol rates either side of the carrier, and,
// for the noise, at one symbol rate, where an idling signal has nothing.
void PskDemod::measureImd() {
  const size_t len = imdRing_.size();
  std::complex<double> acc[6] = {};
  const double at[6] = {0.5, -0.5, 1.5, -1.5, 1.0, -1.0};   // symbol rates from the carrier
  for (size_t i = 0; i < len; ++i) {
    const cf v = imdRing_[(imdPos_ + i) % len];
    const double w = 0.5 - 0.5 * std::cos(kTwoPi * (i + 0.5) / len);
    const std::complex<double> x(v.real() * w, v.imag() * w);
    for (int k = 0; k < 6; ++k) acc[k] += x * std::polar(1.0, -kTwoPi * at[k] * static_cast<double>(i) / kSps);
  }
  const double tones = (std::norm(acc[0]) + std::norm(acc[1])) / imdGain_[0];
  const double products = (std::norm(acc[2]) + std::norm(acc[3])) / imdGain_[1];
  const double noise = (std::norm(acc[4]) + std::norm(acc[5])) / imdGain_[2];
  if (tones <= 0 || tones < kImdMinSnr * noise) return;   // too weak to say: keep the last figure
  // Products lost in the noise: the signal is at least as clean as the noise lets one see.
  const double seen = products >= kImdMinRatio * noise ? products - noise : noise;
  imdDb_ = static_cast<float>(10.0 * std::log10(std::max(seen, 1e-12 * tones) / tones));
  imdValid_ = true;
}

DemodStatus PskDemod::status() const {
  DemodStatus s;
  s.afcOffsetHz = afcOffset_;
  s.quality = quality_;
  s.markLevel = std::min(1.f, level_ * 4.f);
  s.squelched = squelched_ || (cfg_.dcd && !dcd_);
  s.chars = chars_;
  s.imdValid = imdValid_;
  s.imdDb = imdDb_;
  return s;
}

void PskDemod::takeScope(std::vector<ScopePoint>& out) {
  out.insert(out.end(), scope_.begin(), scope_.end());
  scope_.clear();
}

}  // namespace gtty
