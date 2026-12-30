// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/ml_demod.h"

#include <algorithm>
#include <cmath>

namespace gtty {

MlDemod::MlDemod(const DemodConfig& c, const char* name) : name_(name), baudot_(c.params.variant) {
  zm_.assign(kRing, cf{});
  zs_.assign(kRing, cf{});
  zmFast_.assign(kRing, cf{});
  zsFast_.assign(kRing, cf{});
  lm_.assign(kRing, 0.f);
  ls_.assign(kRing, 0.f);
  lw_.assign(kRing, 0.f);
  configure(c);
}

void MlDemod::configure(const DemodConfig& c) {
  // Another baud rate or other tones are another signal.
  const bool retune = period_ == 0 || c.sampleRate != cfg_.sampleRate || c.params.baud != cfg_.params.baud ||
                      c.params.markFreq != cfg_.params.markFreq || c.params.spaceFreq() != cfg_.params.spaceFreq();
  cfg_ = c;
  spb_ = cfg_.sampleRate / cfg_.params.baud;
  step_ = std::max<size_t>(1, static_cast<size_t>(std::lround(spb_ / 16.0)));
  {
    const double perBit = spb_ / static_cast<double>(step_);   // filter outputs per bit
    levelUp_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.25 * perBit)));
    levelDown_ = static_cast<float>(1.0 - std::exp(-1.0 / (16.0 * perBit)));
    levelSteady_ = static_cast<float>(1.0 - std::exp(-1.0 / (tune_.apartAfterBits * perBit)));
  }
  baudot_.setVariant(cfg_.params.variant);
  baudot_.setUnshiftOnSpace(cfg_.params.unshiftOnSpace);
  // Two Hann filters on each tone, centred on the same instant; see Tuning::filterBits.
  // Hann and not a boxcar (the matched filter proper), which lets in a signal a few
  // hundred Hz away.
  auto hann = [&](double bits) {
    std::vector<float> t(std::max<size_t>(8, static_cast<size_t>(std::lround(bits * spb_))));
    double sum = 0;
    for (size_t i = 0; i < t.size(); ++i) { t[i] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * M_PI * (i + 0.5) / t.size())); sum += t[i]; }
    for (auto& v : t) v = static_cast<float>(v / sum * 2.0);
    return t;
  };
  const auto taps = hann(std::max(tune_.filterBits, tune_.fastFilterBits)), fast = hann(std::min(tune_.filterBits, tune_.fastFilterBits));
  if (taps != taps_ || fast != fastTaps_) {
    taps_ = taps;
    fastTaps_ = fast;
    mark_.delay.assign(taps_.size(), cf{});
    space_.delay.assign(taps_.size(), cf{});
    mark_.pos = space_.pos = 0;
  }
  // A filter is centred on the bit it reads: the output of the longer one for the bit
  // that ends at t is complete half its extra length later.
  delay_ = std::max(0.0, (static_cast<double>(taps_.size()) - spb_) / 2.0);
  mark_.setFreq(cfg_.params.markFreq + afcOffset_, cfg_.sampleRate);
  space_.setFreq(cfg_.params.spaceFreq() + afcOffset_, cfg_.sampleRate);
  if (retune) {
    loseSignal(static_cast<double>(pos_));
    useFast_ = false;
    fitLong_ = fitFast_ = 0;
  }
}

void MlDemod::reset() {
  // The sample clock runs on: the voter aligns the engines by it.
  std::fill(mark_.delay.begin(), mark_.delay.end(), cf{});
  std::fill(space_.delay.begin(), space_.delay.end(), cf{});
  mark_.peak = space_.peak = 1e-3f;
  markLevel_ = spaceLevel_ = markSteady_ = spaceSteady_ = 0;
  useFast_ = false;
  fitLong_ = fitFast_ = 0;
  quality_ = 0;
  baudot_.reset();
  loseSignal(static_cast<double>(pos_));
}

void MlDemod::resetAfc() {
  setAfcOffset(0);
}

void MlDemod::setAfcOffset(double offset) {
  afcOffset_ = std::clamp(offset, -cfg_.afcRangeHz, cfg_.afcRangeHz);
  mark_.setFreq(cfg_.params.markFreq + afcOffset_, cfg_.sampleRate);
  space_.setFreq(cfg_.params.spaceFreq() + afcOffset_, cfg_.sampleRate);
}

DemodStatus MlDemod::status() const {
  DemodStatus s;
  s.afcOffsetHz = afcOffset_;
  s.quality = quality_;
  float tot = mark_.peak + space_.peak + 1e-9f;
  s.markLevel = std::min(1.f, mark_.env / tot * 2);
  s.spaceLevel = std::min(1.f, space_.env / tot * 2);
  s.squelched = cfg_.squelch > 0 && quality_ < cfg_.squelch;
  s.chars = chars_;
  s.framingErrors = framingErrors_;
  return s;
}

void MlDemod::takeScope(std::vector<ScopePoint>& out) {
  out.insert(out.end(), scope_.begin(), scope_.end());
  scope_.clear();
}

inline void MlDemod::mix(Channel& ch, float x) {
  ch.delay[ch.pos] = x * cf(static_cast<float>(std::cos(ch.phase)), static_cast<float>(-std::sin(ch.phase)));
  ch.pos = (ch.pos + 1 == ch.delay.size()) ? 0 : ch.pos + 1;
  ch.phase += ch.inc;
  if (ch.phase > 2 * M_PI) ch.phase -= 2 * M_PI;
}

// `taps` over the samples that end `skip` samples before the newest.
inline MlDemod::cf MlDemod::filter(const Channel& ch, const std::vector<float>& taps, size_t skip) const {
  const size_t L = ch.delay.size();
  cf acc{};
  size_t idx = (ch.pos + L - 1 - skip) % L;
  for (size_t k = 0; k < taps.size(); ++k) {
    acc += taps[k] * ch.delay[idx];
    idx = (idx == 0) ? L - 1 : idx - 1;
  }
  return acc;
}

void MlDemod::process(const float* in, size_t n) {
  // The peak followers only scale the scope and the level bars.
  const float decay = static_cast<float>(std::exp(-static_cast<double>(step_) / (0.3 * cfg_.sampleRate)));
  for (size_t i = 0; i < n; ++i) {
    mix(mark_, in[i]);
    mix(space_, in[i]);
    ++pos_;
    if (++untilOutput_ < step_) continue;
    untilOutput_ = 0;
    const cf zm = filter(mark_, taps_, 0), zs = filter(space_, taps_, 0);
    zm_[grid_ % kRing] = zm;
    zs_[grid_ % kRing] = zs;
    const size_t skip = (taps_.size() - fastTaps_.size()) / 2;
    zmFast_[grid_ % kRing] = filter(mark_, fastTaps_, skip);
    zsFast_[grid_ % kRing] = filter(space_, fastTaps_, skip);
    mark_.env = std::abs(zm);
    space_.env = std::abs(zs);
    // The level each tone has when it is on: up within a quarter of a bit, down over
    // sixteen bits, so it holds through the bits the tone is off for.
    markLevel_ += (mark_.env - markLevel_) * (mark_.env > markLevel_ ? levelUp_ : levelDown_);
    spaceLevel_ += (space_.env - spaceLevel_) * (space_.env > spaceLevel_ ? levelUp_ : levelDown_);
    lm_[grid_ % kRing] = markLevel_;
    ls_[grid_ % kRing] = spaceLevel_;
    // How far apart the levels have stayed: flutter takes the tones down in turn, many
    // times a second, and that is not one tone gone.
    markSteady_ += (markLevel_ - markSteady_) * levelSteady_;
    spaceSteady_ += (spaceLevel_ - spaceSteady_) * levelSteady_;
    {
      const float hi = std::max(markSteady_, spaceSteady_), lo = std::min(markSteady_, spaceSteady_);
      const double from = tune_.apartFrom, full = tune_.apartFull;
      float w = 0;
      if (hi > 0 && from > full && lo < from * hi) w = lo <= full * hi ? 1.f : static_cast<float>((from - lo / hi) / (from - full));
      lw_[grid_ % kRing] = w;
    }
    ++grid_;
    mark_.peak = std::max({mark_.env, mark_.peak * decay, 1e-4f});
    space_.peak = std::max({space_.env, space_.peak * decay, 1e-4f});
    const float tot = mark_.peak + space_.peak + 1e-9f;
    scope_.push_back({std::real(zm * cf(static_cast<float>(std::cos(mark_.phase)), static_cast<float>(std::sin(mark_.phase)))) / tot * 2,
                      std::real(zs * cf(static_cast<float>(std::cos(space_.phase)), static_cast<float>(std::sin(space_.phase)))) / tot * 2});
    if (scope_.size() > 4096) scope_.erase(scope_.begin(), scope_.begin() + 2048);
    run();
  }
}

// Whether the seven bits of a character starting at tau, and the half bit after them,
// have all been filtered.
inline bool MlDemod::available(double tau) const {
  return tau + 7.5 * spb_ + delay_ + static_cast<double>(step_) <= static_cast<double>(grid_ * step_);
}

// How a bit reads from the two envelopes, positive for mark, given the level each tone has
// when it is on (M, S) and how far one tone has gone (w, 0 to 1).
//
// Tones of like level: mark envelope minus space envelope. Nothing is compared with a
// level remembered from before, so a fade that takes both tones down together does not
// matter, and that is what most fades do.
//
// One tone well under the other for a second or more (a selective fade that stays, a
// notch, the edge of the receiver's filter): the difference no longer says anything on
// the bits the weak tone carries, since both envelopes are near nothing there. Each tone
// is then read against half its own level and counts by that level, so the tone that is
// there decides alone, on or off. This is the ATC of Kok Chen W7AY, which fldigi uses
// for every bit; here it comes in from 6 dB between the levels and is all there is from
// 14 dB, because the levels lag a fast fade and the first rule does not need them.
float MlDemod::toneDecision(float em, float es, float M, float S, float w) const {
  const float alike = em - es;
  if (w <= 0) return alike;
  const float norm = std::sqrt(0.5f * (M * M + S * S));
  if (norm <= 0) return alike;
  const float apart = ((em - 0.5f * M) * M - (es - 0.5f * S) * S) / norm;
  return w * apart + (1.f - w) * alike;
}

// Mark minus space envelope, and their sum, over the bit that ends at `end`.
bool MlDemod::bit(double end, float& l, float& energy, bool fast) const {
  const int64_t g = static_cast<int64_t>(std::llround((end + delay_) / static_cast<double>(step_))) - 1;
  if (g < 0 || static_cast<uint64_t>(g) >= grid_ || static_cast<uint64_t>(g) + kRing <= grid_) return false;   // not yet, or older than the ring
  const size_t i = static_cast<uint64_t>(g) % kRing;
  const float em = std::abs(fast ? zmFast_[i] : zm_[i]), es = std::abs(fast ? zsFast_[i] : zs_[i]);
  l = toneDecision(em, es, lm_[i], ls_[i], lw_[i]);
  energy = em + es;
  return true;
}

// The character through the filter in use (chooseFilter).
bool MlDemod::evaluate(double tau, Eval& e) const { return evaluate(tau, e, useFast_); }

// How well the start and stop bits of a character read: 1 on a clean signal, 0 on average
// on noise. They are the two bits that are known, so this does not flatter a reading the
// way its quality does, where the data bits always agree with themselves.
float MlDemod::frameFit(const Eval& e) {
  return e.energy > 0 ? std::clamp((-e.l[0] + e.l[6]) / (e.energy * 2.f / 7.f), -1.f, 1.f) : 0.f;
}

// Which of the two filters reads this signal better, from the start and stop bits of the
// last characters through each. The long one unless the short one is clearly ahead, which
// it is on a strong signal with flutter and never on noise.
void MlDemod::chooseFilter(double tau) {
  if (fastTaps_.size() == taps_.size()) { useFast_ = false; return; }
  Eval a, b;
  if (!evaluate(tau, a, false) || !evaluate(tau, b, true)) return;
  const float g = static_cast<float>(tune_.filterChoiceGain);
  fitLong_ += g * (frameFit(a) - fitLong_);
  fitFast_ += g * (frameFit(b) - fitFast_);
  const float margin = static_cast<float>(tune_.filterChoiceMargin);
  if (!useFast_ && fitFast_ > fitLong_ + margin) useFast_ = true;
  else if (useFast_ && fitFast_ < fitLong_ + 0.5f * margin) useFast_ = false;
}

bool MlDemod::evaluate(double tau, Eval& e, bool fast) const {
  if (!available(tau)) return false;
  e.energy = 0;
  e.idle = 0;
  for (int k = 0; k < 7; ++k) {
    float energy;
    if (!bit(tau + (k + 1) * spb_, e.l[k], energy, fast)) return false;
    e.energy += energy;
    e.idle += e.l[k];
  }
  float unused;
  if (!bit(tau + 7.5 * spb_, e.stopMore, unused, fast)) return false;
  e.score = -e.l[0] + e.l[6];
  e.code = 0;
  for (int k = 1; k <= 5; ++k) {
    e.score += std::fabs(e.l[k]);
    if (e.l[k] > 0) e.code |= static_cast<uint8_t>(1u << (k - 1));
  }
  return true;
}

// A character good enough to take as the start of a transmission.
bool MlDemod::startsHere(const Eval& e, double need) const {
  return e.l[0] < 0 && e.l[6] > 0 && e.score > e.idle && e.quality() >= need;
}

// From a first instant that will do as a start, the best one within a bit.
void MlDemod::refine(double& tau, Eval& e) const {
  const double from = tau;
  for (double t = from + static_cast<double>(step_); t <= from + spb_; t += static_cast<double>(step_)) {
    Eval e2;
    if (evaluate(t, e2) && e2.l[0] < 0 && e2.l[6] > 0 && timingScore(e2) > timingScore(e)) { e = e2; tau = t; }
  }
}

bool MlDemod::sound(const Eval& e) const {
  return e.l[0] < 0 && e.l[6] > 0 && e.quality() >= tune_.doubt;
}

// What the timing is chosen by: the character's score and, when the stop bit is one and a
// half bits or longer, the half bit after the first. Without it a run of blanks (five
// spaces and a stop bit) reads nearly as well a bit late, as the letter T, and better
// than that when the mark tone is the stronger of the two.
double MlDemod::timingScore(const Eval& e) const {
  return e.score + (period_ > 7.25 * spb_ ? tune_.stopWeight * e.stopMore : 0.0);
}

// How well start and stop bits fit when the last few characters are taken to have started
// `shift` away from where they were taken to start: 1 when every start bit reads space and
// every stop bit mark, 0 when they read at random, as they do on noise and on a signal
// framed wrongly.
double MlDemod::framing(double tau, double shift, int chars) const {
  double fit = 0, energy = 0;
  for (int n = 0; n < chars; ++n) {
    Eval e;
    if (!evaluate(tau + shift - n * period_, e)) continue;
    fit += -e.l[0] + e.l[6];
    energy += e.energy * 2.0 / 7.0;
    if (period_ > 7.25 * spb_) {   // the rest of a longer stop bit is mark as well
      fit += e.stopMore;
      energy += e.energy / 7.0;
    }
  }
  return energy > 0 ? fit / energy : 0.0;
}

// Looks for a better framing of the last `chars` characters than the one in use. True
// when there is one; tau is moved to it.
bool MlDemod::reframe(double pred, double& tau, int chars) const {
  if (chars < 2) return false;
  const double now = framing(pred, 0, chars);
  double best = 0, bestFit = now;
  const double halfPeriod = period_ / 2.0;
  for (double d = -halfPeriod; d <= halfPeriod; d += static_cast<double>(step_)) {
    const double f = framing(pred, d, chars);   // of the characters before, where the latest is still to come
    if (f > bestFit) { bestFit = f; best = d; }
  }
  if (std::fabs(best) < 0.3 * spb_ || bestFit < tune_.frameFit || bestFit - now < tune_.frameGain) return false;
  tau = pred + best;
  return true;
}

void MlDemod::run() {
  const double step = static_cast<double>(step_);
  for (;;) {
    // Never look back further than the ring holds.
    const double oldest = static_cast<double>(grid_ > kRing ? (grid_ - kRing + 8) * step_ : 0);
    if (st_ == St::Search) {
      if (cursor_ < oldest) cursor_ = oldest;
      if (!available(cursor_ + spb_)) return;   // the character and a bit more, to find its best instant
      if ((inSignal_ || !held_.empty()) && cursor_ - lastSound_ > tune_.maxDoubtful * period_) loseSignal(cursor_);
      Eval e;
      const double need = inSignal_ ? tune_.reacquire : tune_.acquire;
      if (!evaluate(cursor_, e) || !startsHere(e, need)) {
        cursor_ += step;
        continue;
      }
      double best = cursor_;
      Eval eb = e;
      refine(best, eb);
      // A signal that has been there for a while (the receiver was tuned to it in the
      // middle of a transmission) is found in the middle of a character as easily as at
      // its start, and text like RYRY reads well in more than one framing. What was
      // received before tells them apart: the start and stop bits of the characters
      // before this one, if there were any, fit only in the right one.
      if (!inSignal_ && held_.empty()) {
        double tau = best;
        if (reframe(best, tau, tune_.frameChars)) {
          cursor_ = (tau > best ? tau : tau + period_) - 2.0 * step;
          continue;
        }
      }
      lastWasSound_ = false;   // the gap before this character says nothing about the period
      run_ = 0;
      accept(best, eb, best);
      continue;
    }
    // Sync: the next character is expected one period after the last.
    const double pred = last_ + period_;
    const double half = 0.5 * spb_ + 2.0 * step;
    if (pred - half < oldest) { loseSignal(oldest); continue; }
    if (!available(pred + half)) return;
    // A stop bit may be any length: the sender pauses between characters typed by hand,
    // and some machines stretch one now and then. Then the bit where the start bit should
    // be is mark, at the level the signal had. In a fade it is not (there is next to
    // nothing in either tone), so a fade does not end up here and keeps its timing. After
    // a pause the next start edge is the first space to come, as for any teleprinter.
    Eval ep;
    if (!evaluate(pred, ep)) { loseSignal(pred); continue; }
    if (ep.l[0] > tune_.pause * level_) {
      // One character and then a steady mark is a signal as well.
      if (!inSignal_ && !held_.empty() && ep.energy > 0 && ep.idle / ep.energy >= tune_.steadyMark) confirm();
      st_ = St::Search;
      cursor_ = pred - half;
      continue;
    }
    double best = pred, bestValue = -1e30;
    Eval eb{};
    for (double t = pred - half; t <= pred + half; t += step) {
      Eval e;
      if (!evaluate(t, e)) continue;
      const double value = timingScore(e) - tune_.timingPenalty * e.energy / 7.0 * std::fabs(t - pred) / spb_;
      if (value > bestValue) { bestValue = value; best = t; eb = e; }
    }
    // A search can settle a bit late on a signal it met in the middle of a character, so
    // the first characters after one are checked like the doubtful ones below.
    const bool ok = sound(eb);
    if (ok && run_ > tune_.frameChars) {
      // Follow the signal's timing, but not all the way: one character is a noisy measure.
      accept(best, eb, pred + tune_.timingGain * (best - pred));
      continue;
    }
    // A doubtful character says nothing about the timing: keep the expected instant. But
    // doubt on a signal that is plainly there means the framing is off, not the signal.
    double tau = ok ? best : pred;
    // The characters since the last search came one period apart, so their start and
    // stop bits can be checked together; fewer than four of them say too little.
    if (run_ >= 3 && reframe(pred, tau, std::min(tune_.frameChars, run_ + 1))) lastWasSound_ = false;
    if (!available(tau)) return;   // the other framing's character is still coming in
    Eval e;
    if (!evaluate(tau, e)) { loseSignal(pred); continue; }
    accept(tau, e, ok && tau == best ? pred + tune_.timingGain * (best - pred) : tau);
  }
}

// tau is where the character was read, track where the timing is taken to be after it.
void MlDemod::accept(double tau, const Eval& e, double track) {
  const float q = std::clamp(e.quality(), 0.f, 1.f);
  const bool ok = sound(e);
  const bool wasSync = st_ == St::Sync;
  ++chars_;
  ++run_;
  if (e.l[0] >= 0 || e.l[6] <= 0) ++framingErrors_;
  quality_ = 0.8f * quality_ + 0.2f * q;
  if (ok) {
    if (wasSync && lastWasSound_) {
      // From where this character was read to where the last one was, not between the
      // instants the timing was left at: those lag a period that is still being learned,
      // by the share the timing does not follow. The first intervals count in full (the
      // mean of what has been measured), so that a sender with one stop bit or two is
      // followed from its second character: at the tenth of the way per character that
      // is right for a period already known, the expected instant of a 7-bit character
      // was outside the instants tried by the third.
      const double interval = tau - lastTau_;
      if (interval > 6.9 * spb_ && interval < 8.1 * spb_)
        period_ += std::max(tune_.periodGain, 1.0 / ++periodN_) * (interval - period_);
    }
    lastTau_ = tau;
    applyAfc(tau, e);
    lastSound_ = tau;
    level_ = std::max(e.score / 7.f, level_ * static_cast<float>(tune_.levelHold));
  }
  // Start and stop bits are known: how well they read is 1 on a signal and 0 on average
  // on noise, where the quality is not (the data bits always agree with themselves).
  const float fit = frameFit(e);
  chooseFilter(tau);
  presence_ += static_cast<float>(tune_.presenceGain) * (fit - presence_);
  const bool squelched = cfg_.squelch > 0 && quality_ < cfg_.squelch;
  if (onCode) onCode(CodeEvent{e.code, true, squelched ? 0.f : q, static_cast<uint64_t>(tau + 7.0 * spb_)});
  last_ = track;
  lastWasSound_ = ok;
  st_ = St::Sync;
  held_.push_back(e.code);
  const double next = tau + 7.0 * spb_;
  if (inSignal_) {
    if (presence_ < tune_.lost) loseSignal(next);   // start and stop bits have read at random for a while
    else if (ok) confirm();
    else if (++doubtful_ > tune_.maxDoubtful) loseSignal(next);
    return;
  }
  // Not a signal yet. The search found one character; noise does that now and then. A
  // second sound one where the first says it should be makes it a signal.
  if (!ok) loseSignal(next);
  else if (wasSync) confirm();
  else presence_ = fit;
}

// The signal found is one, or the fade is over: print what was held back.
void MlDemod::confirm() {
  inSignal_ = true;
  doubtful_ = 0;
  if (!(cfg_.squelch > 0 && quality_ < cfg_.squelch))
    for (uint8_t code : held_) print(code);
  held_.clear();
}

void MlDemod::loseSignal(double resumeAt) {
  held_.clear();
  doubtful_ = 0;
  inSignal_ = false;
  lastWasSound_ = false;
  run_ = 0;
  presence_ = 0;
  level_ = 0;
  period_ = 7.5 * spb_;
  periodN_ = 0;
  st_ = St::Search;
  cursor_ = resumeAt;
}

void MlDemod::print(uint8_t code) {
  auto ch = baudot_.decode(code);
  if (ch && onChar) onChar(*ch);
}

// Mean frequency error of the tone each bit carried: how far the phase of its filter
// output turned over the last quarter of the bit.
void MlDemod::applyAfc(double tau, const Eval& e) {
  if (!cfg_.afc) return;
  const int back = std::max(1, static_cast<int>(std::lround(spb_ / 4.0 / static_cast<double>(step_))));
  const double dt = back * static_cast<double>(step_) / cfg_.sampleRate;
  double sum = 0, weight = 0;
  for (int k = 0; k < 7; ++k) {
    const bool markBit = k == 6 || (k >= 1 && ((e.code >> (k - 1)) & 1));
    const int64_t g = static_cast<int64_t>(std::llround((tau + (k + 1) * spb_ + delay_) / static_cast<double>(step_))) - 1;
    if (g < back) continue;
    const auto& z = markBit ? zm_ : zs_;
    const cf z1 = z[static_cast<uint64_t>(g) % kRing], z0 = z[static_cast<uint64_t>(g - back) % kRing];
    const double w = std::abs(z1) * std::abs(z0);
    if (w <= 0) continue;
    sum += w * std::arg(z1 * std::conj(z0)) / (2.0 * M_PI * dt);
    weight += w;
  }
  if (weight <= 0) return;
  const double err = sum / weight;
  if (std::fabs(err) > cfg_.params.baud) return;
  afcOffset_ = std::clamp(afcOffset_ + cfg_.afcGain * err, -cfg_.afcRangeHz, cfg_.afcRangeHz);
  mark_.setFreq(cfg_.params.markFreq + afcOffset_, cfg_.sampleRate);
  space_.setFreq(cfg_.params.spaceFreq() + afcOffset_, cfg_.sampleRate);
}

}  // namespace gtty
