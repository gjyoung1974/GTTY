// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/modem/voter.h"

#include <algorithm>
#include <cmath>

namespace gtty {

void Voter::configure(int nSlots, double charSamples, uint64_t holdSamples, BaudotVariant v, bool uos) {
  nSlots_ = nSlots;
  votes_.assign(nSlots, true);
  slotWeight_.resize(nSlots, 1.f);
  witness_.resize(nSlots);
  for (int s = 0; s < nSlots; ++s) witness_[s] = s;
  charSamples_ = charSamples;
  hold_ = holdSamples;
  baudot_.setVariant(v);
  variant_ = v;
  baudot_.setUnshiftOnSpace(uos);
  groups_.clear();
}

void Voter::setVoting(int slot, bool votes) {
  if (slot >= 0 && slot < nSlots_) votes_[slot] = votes;
}

void Voter::setWeight(int slot, float weight) {
  if (slot >= 0 && slot < nSlots_) slotWeight_[slot] = weight;
}

void Voter::setWitness(int slot, int witness) {
  if (slot >= 0 && slot < nSlots_) witness_[slot] = witness;
}

void Voter::reset() {
  pending_.clear();
  inSignal_ = false;
  lastSound_ = 0;
  lastOut_ = 0;
  groups_.clear();
  baudot_.reset();
}

void Voter::add(int slot, const CodeEvent& e) {
  if (slot < 0 || slot >= nSlots_ || !votes_[slot] || !e.valid) return;
  // Join the group whose end time is within half a character and that has no
  // vote from this engine yet; otherwise open a new group.
  const double half = charSamples_ * 0.5;
  for (auto& g : groups_) {
    double dt = static_cast<double>(e.sample) - static_cast<double>(g.t0);
    if (std::fabs(dt) < half && g.code[slot] < 0) {
      g.code[slot] = static_cast<int8_t>(e.code);
      g.conf[slot] = e.confidence;
      if (e.sample < g.t0) g.t0 = e.sample;
      return;
    }
  }
  Group g;
  g.t0 = e.sample;
  g.code.assign(nSlots_, -1);
  g.conf.assign(nSlots_, 0.f);
  g.code[slot] = static_cast<int8_t>(e.code);
  g.conf[slot] = e.confidence;
  // Keep groups ordered by time.
  auto it = std::upper_bound(groups_.begin(), groups_.end(), g, [](const Group& a, const Group& b) { return a.t0 < b.t0; });
  groups_.insert(it, g);
}

void Voter::emit(const Pending& p) {
  strength_ = p.strength;
  if (onCode) onCode(p.code, p.confidence, p.agree, p.total);
  auto ch = baudot_.decode(p.code);
  if (ch) {
    lastOut_ = *ch;
    if (onChar) onChar(*ch);
  }
}

void Voter::flushPending() {
  for (const Pending& p : pending_) emit(p);
  pending_.clear();
}

// The transmission is over. Of the doubtful characters held back at its end, those that
// two witnesses agreed on were its last ones, sent into a fade; the rest is what the
// noise after it spelled. A space sets the next transmission apart from this one: with
// the noise between them no longer printed, nothing else would.
void Voter::endTransmission() {
  for (const Pending& p : pending_)
    if (p.backers >= 2) emit(p);
  pending_.clear();
  inSignal_ = false;
  if (lastOut_ && lastOut_ != ' ' && lastOut_ != '\n' && lastOut_ != '\r' && onChar) {
    strength_ = 0;
    onChar(' ');
    lastOut_ = ' ';
  }
}

void Voter::advance(uint64_t now) {
  while (!groups_.empty() && groups_.front().t0 + hold_ <= now) {
    decide(groups_.front());
    groups_.pop_front();
  }
  // Decisions arrive hold_ late, so allow for that before calling it quiet.
  if (inSignal_ && static_cast<double>(now) - static_cast<double>(lastSound_) > static_cast<double>(hold_) + kQuietChars * charSamples_)
    endTransmission();
}

void Voter::finish() {
  while (!groups_.empty()) {
    decide(groups_.front(), true);
    groups_.pop_front();
  }
  flushPending();
  inSignal_ = false;
}

// What is known about the text before it is read: in figures nearly everything is a
// digit or one of a few signs. An engine that reads BELL, WRU or a sign hardly ever
// used, against another that reads a digit, is the one that is wrong ten times in
// eleven. This only weighs between engines that disagree. A code they all read is
// printed as it is, whatever it is, so nothing that is really sent is lost.
// tests/bench_channel.cpp --seeds 3, 2026-12-27, all profiles: 14.1 % character errors
// to 13.8 %, none of the 120 points more than 0.1 worse; the W6IWI recordings 2.04 % to
// 1.96 % (40 m) and 0.68 % unchanged (20 m).
// Two more were tried and are not used. Blank as unlikely: 13.6 % on the bench, where
// none is sent, but 0.68 % to 0.81 % on the 20 m recording, where the station sends
// them. A figures shift as unlikely: it is common in contest traffic, and holding it
// back cost up to a point there.
float Voter::prior(int code) const {
  if (!baudot_.inFigures() || code == baudot::LTRS || code == baudot::FIGS || code == baudot::SPACE || code == baudot::BLANK) return 1.f;
  const char ch = baudot::figuresTable(variant_)[code];
  const bool usual = (ch >= '0' && ch <= '9') || ch == '\n' || ch == '\r' || ch == '-' || ch == '/' || ch == '.' || ch == ',' || ch == '?';
  return usual ? 1.f : kUnlikely;
}

void Voter::decide(const Group& g, bool late) {
  // What decides is each engine's weight times the cube of its confidence: an engine
  // that is sure outvotes two that are half sure. With the confidence itself, two
  // matched-filter engines guessing the same way in a fade overruled an ML engine that
  // had read the character well (tests/bench_channel.cpp --seeds 3, 2026-12-27, all
  // profiles: 14.5 % character errors to 14.1 %, continuous text at -6 dB 33.5 % to
  // 32.3 %). The share of the vote that is reported stays in terms of the confidence
  // itself.
  float weight[32] = {0}, decides[32] = {0};
  int count[32] = {0};
  int total = 0;
  for (int s = 0; s < nSlots_; ++s) {
    if (g.code[s] < 0) continue;
    ++total;
    const float conf = std::max(0.05f, g.conf[s]);
    weight[g.code[s]] += slotWeight_[s] * conf;
    decides[g.code[s]] += slotWeight_[s] * conf * conf * conf;
    count[g.code[s]]++;
  }
  if (total == 0) return;
  for (int c = 0; c < 32; ++c) decides[c] *= prior(c);
  int best = 0;
  for (int c = 1; c < 32; ++c)
    if (decides[c] > decides[best]) best = c;
  float sumAll = 0;
  for (int c = 0; c < 32; ++c) sumAll += weight[c];
  float confidence = sumAll > 0 ? weight[best] / sumAll : 0.f;
  // What stands behind the decision: the confidence of each witness that agrees with it
  // (the surest of its engines), as a plain mean over all witnesses that may vote or as
  // the mean by weight, whichever is the larger: a heavier engine can carry a character
  // alone, but its silence takes nothing from what the others agree on. With fewer than
  // two witnesses among the voters, every engine is taken as one. In finish() a witness
  // that has not spoken is late, not silent, and is left out of both means.
  std::vector<int> ids;
  for (int s = 0; s < nSlots_; ++s)
    if (votes_[s] && std::find(ids.begin(), ids.end(), witness_[s]) == ids.end()) ids.push_back(witness_[s]);
  const bool grouped = ids.size() >= 2;
  if (!grouped) { ids.clear(); for (int s = 0; s < nSlots_; ++s) if (votes_[s]) ids.push_back(s); }
  float agreed = 0, agreedByWeight = 0, all = 0;
  int backers = 0, counted = 0;
  for (int id : ids) {
    float conf = -1, byWeight = 0, heaviest = 0;
    bool spoke = false;
    for (int s = 0; s < nSlots_; ++s) {
      if (!votes_[s] || (grouped ? witness_[s] : s) != id) continue;
      heaviest = std::max(heaviest, slotWeight_[s]);
      if (g.code[s] >= 0) spoke = true;
      if (g.code[s] != best) continue;
      conf = std::max(conf, g.conf[s]);
      byWeight = std::max(byWeight, slotWeight_[s] * g.conf[s]);
    }
    if (late && !spoke) continue;
    ++counted;
    all += heaviest;
    if (conf >= 0) { agreed += conf; agreedByWeight += byWeight; ++backers; }
  }
  const int witnesses = static_cast<int>(ids.size());
  // A lone, weak opinion (others silent, e.g. squelched) is not worth printing, and
  // among several witnesses not worth holding back either: it is left out, so that it
  // does not count towards the run of doubtful decisions that ends a transmission.
  if (total == 1 && (witnesses >= 2 ? decides[best] : weight[best]) < 0.2f) return;
  strength_ = counted > 0 ? std::max(agreed / static_cast<float>(counted), all > 0 ? agreedByWeight / all : 0.f) : 0.f;
  const Pending now{static_cast<uint8_t>(best), strength_, confidence, count[best], total, backers};
  // Between transmissions the matched-filter engines go on printing what the noise
  // spells, each something different, while the correlator mostly stays silent, and the
  // ML engine reads a few more characters out of the noise after each transmission.
  // Voting on that would print the noise of all of them, and the merged pane would read
  // worse than any one engine. So a transmission has to start with a decision two
  // witnesses stand behind. Inside one, a decision is held back when it is doubtful (a
  // fade, a static crash), and also when a single witness stands behind it less firmly
  // than it takes to start a transmission: what is held is printed when a sound decision
  // follows, and a run of held ones, or a while without a sound one, ends the
  // transmission. A single voting engine is passed through as it is.
  if (witnesses >= 2) {
    if (!inSignal_) {
      if (strength_ < kEnterStrength || backers < 2) return;
      inSignal_ = true;
    } else if (strength_ < kDoubtStrength || (backers < 2 && strength_ < kEnterStrength)) {
      pending_.push_back(now);
      if (pending_.size() > kMaxDoubtful) endTransmission();
      return;
    }
    flushPending();
    lastSound_ = g.t0;
  } else {
    flushPending();
    inSignal_ = false;
  }
  emit(now);
}

}  // namespace gtty
