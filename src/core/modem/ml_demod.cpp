#include "core/modem/ml_demod.h"

#include <algorithm>
#include <cmath>

namespace gtty {

MlDemod::MlDemod(const DemodConfig& c, const char* name) : name_(name), baudot_(c.params.variant) {
  zm_.assign(kRing, cf{});
  zs_.assign(kRing, cf{});
  configure(c);
}

void MlDemod::configure(const DemodConfig& c) {
  // Another baud rate or other tones are another signal.
  const bool retune = period_ == 0 || c.sampleRate != cfg_.sampleRate || c.params.baud != cfg_.params.baud ||
                      c.params.markFreq != cfg_.params.markFreq || c.params.spaceFreq() != cfg_.params.spaceFreq();
  cfg_ = c;
  spb_ = cfg_.sampleRate / cfg_.params.baud;
  step_ = std::max<size_t>(1, static_cast<size_t>(std::lround(spb_ / 16.0)));
  baudot_.setVariant(cfg_.params.variant);
  baudot_.setUnshiftOnSpace(cfg_.params.unshiftOnSpace);
  // One bit of Hann window: the whole bit decides it, and a signal a few hundred Hz away
  // stays out, which a boxcar (the matched filter proper) lets in.
  const size_t L = std::max<size_t>(8, static_cast<size_t>(std::lround(spb_)));
  if (taps_.size() != L) {
    taps_.resize(L);
    double s = 0;
    for (size_t i = 0; i < L; ++i) { taps_[i] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * M_PI * (i + 0.5) / L)); s += taps_[i]; }
    for (auto& t : taps_) t = static_cast<float>(t / s * 2.0);
    mark_.delay.assign(L, cf{});
    space_.delay.assign(L, cf{});
    mark_.pos = space_.pos = 0;
  }
  mark_.setFreq(cfg_.params.markFreq + afcOffset_, cfg_.sampleRate);
  space_.setFreq(cfg_.params.spaceFreq() + afcOffset_, cfg_.sampleRate);
  if (retune) loseSignal(static_cast<double>(pos_));
}

void MlDemod::reset() {
  // The sample clock runs on: the voter aligns the engines by it.
  std::fill(mark_.delay.begin(), mark_.delay.end(), cf{});
  std::fill(space_.delay.begin(), space_.delay.end(), cf{});
  mark_.peak = space_.peak = 1e-3f;
  quality_ = 0;
  baudot_.reset();
  loseSignal(static_cast<double>(pos_));
}

void MlDemod::resetAfc() {
  afcOffset_ = 0;
  mark_.setFreq(cfg_.params.markFreq, cfg_.sampleRate);
  space_.setFreq(cfg_.params.spaceFreq(), cfg_.sampleRate);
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

inline MlDemod::cf MlDemod::filter(const Channel& ch) const {
  const size_t L = taps_.size();
  cf acc{};
  size_t idx = ch.pos == 0 ? L - 1 : ch.pos - 1;   // the newest sample
  for (size_t k = 0; k < L; ++k) {
    acc += taps_[k] * ch.delay[idx];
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
    const cf zm = filter(mark_), zs = filter(space_);
    zm_[grid_ % kRing] = zm;
    zs_[grid_ % kRing] = zs;
    ++grid_;
    mark_.env = std::abs(zm);
    space_.env = std::abs(zs);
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
  return tau + 7.5 * spb_ + static_cast<double>(step_) <= static_cast<double>(grid_ * step_);
}

// Mark minus space envelope, and their sum, over the bit that ends at `end`.
bool MlDemod::bit(double end, float& l, float& energy) const {
  const int64_t g = static_cast<int64_t>(std::llround(end / static_cast<double>(step_))) - 1;
  if (g < 0 || static_cast<uint64_t>(g) >= grid_ || static_cast<uint64_t>(g) + kRing <= grid_) return false;   // not yet, or older than the ring
  const float em = std::abs(zm_[static_cast<uint64_t>(g) % kRing]), es = std::abs(zs_[static_cast<uint64_t>(g) % kRing]);
  l = em - es;
  energy = em + es;
  return true;
}

bool MlDemod::evaluate(double tau, Eval& e) const {
  if (!available(tau)) return false;
  e.energy = 0;
  e.idle = 0;
  for (int k = 0; k < 7; ++k) {
    float energy;
    if (!bit(tau + (k + 1) * spb_, e.l[k], energy)) return false;
    e.energy += energy;
    e.idle += e.l[k];
  }
  float unused;
  if (!bit(tau + 7.5 * spb_, e.stopMore, unused)) return false;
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
      const double interval = track - last_;
      if (interval > 6.9 * spb_ && interval < 8.1 * spb_) period_ += tune_.periodGain * (interval - period_);
    }
    applyAfc(tau, e);
    lastSound_ = tau;
    level_ = std::max(e.score / 7.f, level_ * static_cast<float>(tune_.levelHold));
  }
  // Start and stop bits are known: how well they read is 1 on a signal and 0 on average
  // on noise, where the quality is not (the data bits always agree with themselves).
  const float fit = e.energy > 0 ? std::clamp((-e.l[0] + e.l[6]) / (e.energy * 2.f / 7.f), -1.f, 1.f) : 0.f;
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
    const int64_t g = static_cast<int64_t>(std::llround((tau + (k + 1) * spb_) / static_cast<double>(step_))) - 1;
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
