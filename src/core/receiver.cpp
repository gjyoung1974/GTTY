// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/receiver.h"

#include <algorithm>
#include <chrono>

#include "core/dsp/rtty_acquisition.h"

namespace gtty {

Receiver::Receiver(AudioEngine* engine, EventQueue* events)
    : engine_(engine), events_(events), spectrum_(4096, kInternalRate, 0.875) {
  cfg_.sampleRate = kInternalRate;
  addDefaultDecoders(bank_, cfg_);
  tube_.configure(kInternalRate, cfg_.params.markFreq, cfg_.params.spaceFreq(), cfg_.params.baud);
  pendingText_.resize(bank_.size() + 1);   // + the voted stream
  trailing_.resize(bank_.size() + 1);
  lastConfidence_.assign(bank_.size(), 0.f);
  // Each engine reports a code with its confidence, then the character it decodes to.
  bank_.onCode = [this](int slot, const CodeEvent& e) {
    if (slot < static_cast<int>(lastConfidence_.size())) lastConfidence_[slot] = e.confidence;
    voter_.add(slot, e);
  };
  bank_.onChar = [this](int slot, char c) {
    if (slot < static_cast<int>(lastConfidence_.size())) trailing_[slot].feed(c, lastConfidence_[slot], samplePos_, pendingText_[slot]);
  };
  voter_.onChar = [this](char c) { trailing_[voteSlot()].feed(c, voter_.lastStrength(), samplePos_, pendingText_[voteSlot()]); };
  rebuildVoter();
  pskCfg_.sampleRate = kInternalRate;
  psk_.configure(pskCfg_);
  oliviaCfg_.sampleRate = kInternalRate;
  olivia_.configure(oliviaCfg_);
  // Varicode and Olivia carry all of ASCII; the panes take printable text and line ends.
  psk_.onChar = [this](char c) {
    if (c == '\t') c = ' ';
    if ((c >= 32 && c < 127) || c == '\n' || c == '\r') pendingText_[voteSlot()].push_back(c);
  };
  olivia_.onChar = psk_.onChar;
  cwCfg_.sampleRate = kInternalRate;
  cw_.configure(cwCfg_);
  cwScope_.configure(kInternalRate, cwCfg_.toneHz);
  cw_.onChar = psk_.onChar;
}

void Receiver::setMode(RxMode m) {
  std::lock_guard<std::mutex> lk(mu_);
  if (m == mode_) return;
  // Nothing half decoded in one mode is finished in the other.
  for (auto& t : pendingText_) t.clear();
  voter_.reset();
  for (auto& t : trailing_) t.reset();
  if (skimmerOn_) skimmer_.collect([](double, float, const std::string&) {});
  mode_ = m;
  pskCfg_.baud = pskBaud(m);
  pskCfg_.qpsk = isQpsk(m);
  psk_.configure(pskCfg_);
  psk_.reset();
  if (isOlivia(m)) {
    oliviaCfg_.tones = modemInfo(m).tones;
    oliviaCfg_.bandwidthHz = modemInfo(m).bandwidthHz;
    oliviaCfg_.contestia = isContestia(m);
    olivia_.configure(oliviaCfg_);
  }
  olivia_.reset();
  cw_.reset();
  configurePskSkimmer();
}

void Receiver::configurePskSkimmer() {
  if (skimmerOn_ && isPsk(mode_)) pskSkimmer_.configure(kInternalRate, pskBaud(mode_), isQpsk(mode_), pskCfg_.reverse, skimLo_, skimHi_);
  else pskSkimmer_.clear();
}

void Receiver::setAudioReverse(bool lowerSideband) {
  std::lock_guard<std::mutex> lk(mu_);
  if (pskCfg_.reverse == lowerSideband && oliviaCfg_.reverse == lowerSideband) return;
  pskCfg_.reverse = lowerSideband;
  psk_.configure(pskCfg_);
  oliviaCfg_.reverse = lowerSideband;
  olivia_.configure(oliviaCfg_);
  configurePskSkimmer();
}

void Receiver::setOliviaOptions(double searchHz, int holdBlocks) {
  std::lock_guard<std::mutex> lk(mu_);
  oliviaCfg_.searchHz = searchHz;
  oliviaCfg_.holdBlocks = holdBlocks;
  olivia_.configure(oliviaCfg_);
}

void Receiver::configurePsk(const PskConfig& c) {
  std::lock_guard<std::mutex> lk(mu_);
  const bool reverse = pskCfg_.reverse;
  pskCfg_ = c;
  pskCfg_.sampleRate = kInternalRate;
  pskCfg_.baud = pskBaud(mode_);
  pskCfg_.qpsk = isQpsk(mode_);
  pskCfg_.reverse = reverse;
  psk_.configure(pskCfg_);
  oliviaCfg_.centerHz = c.carrierHz;
  oliviaCfg_.afc = c.afc;
  oliviaCfg_.squelch = c.squelch;
  olivia_.configure(oliviaCfg_);
}

void Receiver::configureCw(const CwConfig& c) {
  std::lock_guard<std::mutex> lk(mu_);
  cwCfg_ = c;
  cwCfg_.sampleRate = kInternalRate;
  cw_.configure(cwCfg_);
  cwScope_.configure(kInternalRate, cwCfg_.toneHz);
}

DemodStatus Receiver::audioStatus() const {
  std::lock_guard<std::mutex> lk(mu_);
  return isCw(mode_) ? cw_.status() : isOlivia(mode_) ? olivia_.status() : psk_.status();
}

void Receiver::rebuildVoter() {
  uint64_t hold = 0;
  for (size_t i = 0; i < bank_.size(); ++i) {
    const auto& s = bank_.slot(i);
    if (s.enabled && s.votes) hold = std::max(hold, s.demod->latencySamples());
  }
  double charSamples = cfg_.params.charPeriod() * kInternalRate;
  hold += static_cast<uint64_t>(0.75 * charSamples);
  voter_.configure(static_cast<int>(bank_.size()), charSamples, hold, cfg_.params.variant, cfg_.params.unshiftOnSpace);
  for (size_t i = 0; i < bank_.size(); ++i) voter_.setVoting(static_cast<int>(i), bank_.slot(i).enabled && bank_.slot(i).votes);
  // The ML engine goes on reading through fades, where the others fall silent or print
  // what a wrong start bit gives them. One vote among four would lose those characters
  // to the vote's noise gate, or to two engines wrong in the same way. With three it
  // decides unless the others agree against it: on the W6IWI recordings the vote's
  // error rate is 2.2 % (40 m) and 0.9 % (20 m) with it, 3.1 % and 1.0 % with a weight of
  // one, and ten minutes of noise still print one character. Four since the vote goes
  // by the cube of the confidence (Voter::decide): 2.0 % and 0.7 % on those recordings,
  // and more than five costs contest traffic what it gains on continuous text.
  voter_.setWeight(kSlotMl, 4.f);
  // A and B are one decoder with two filters: one witness between them.
  if (bank_.size() > static_cast<size_t>(kSlotB)) voter_.setWitness(kSlotB, kSlotA);
}

void Receiver::setSlotEnabled(size_t slot, bool enabled, bool votes) {
  std::lock_guard<std::mutex> lk(mu_);
  if (slot >= bank_.size()) return;
  bank_.slot(slot).enabled = enabled;
  bank_.slot(slot).votes = votes;
  rebuildVoter();
}

void Receiver::configureSlot(size_t slot, const std::function<void(DemodConfig&)>& edit) {
  std::lock_guard<std::mutex> lk(mu_);
  if (slot >= bank_.size()) return;
  DemodConfig c = bank_.slot(slot).demod->config();
  edit(c);
  bank_.slot(slot).demod->configure(c);
  rebuildVoter();
}

void Receiver::setSkimmer(bool on, double loHz, double hiHz, double stepHz) {
  std::lock_guard<std::mutex> lk(mu_);
  skimmerOn_ = on && stepHz > 0;
  skimLo_ = loHz; skimHi_ = hiHz; skimStep_ = stepHz;
  if (skimmerOn_) skimmer_.configure(cfg_, skimLo_, skimHi_, skimStep_);
  else skimmer_.clear();
  configurePskSkimmer();
}

Receiver::~Receiver() { stop(); }

void Receiver::configure(const DemodConfig& base) {
  std::lock_guard<std::mutex> lk(mu_);
  if (base.params.markFreq != cfg_.params.markFreq || base.params.spaceFreq() != cfg_.params.spaceFreq() ||
      base.params.baud != cfg_.params.baud || base.afcRangeHz != cfg_.afcRangeHz ||
      base.spectralAfc != cfg_.spectralAfc || base.afc != cfg_.afc) {
    acquisitionDone_ = false;
    acquisitionStable_ = 0;
  }
  cfg_ = base;
  cfg_.sampleRate = kInternalRate;
  bank_.configureAll(cfg_);
  tube_.configure(kInternalRate, cfg_.params.markFreq, cfg_.params.spaceFreq(), cfg_.params.baud);
  rebuildVoter();
  if (skimmerOn_) skimmer_.configure(cfg_, skimLo_, skimHi_, skimStep_);
}

void Receiver::resetAfc() {
  std::lock_guard<std::mutex> lk(mu_);
  bank_.resetAfcAll();
  psk_.resetAfc();
  olivia_.resetAfc();
  ++afcEpoch_;
  acquisitionDone_ = false;
  acquisitionStable_ = 0;
}

void Receiver::setScopeTube(bool on) {
  std::lock_guard<std::mutex> lk(mu_);
  tubeOn_ = on;
}

void Receiver::setAdaptiveNotch(bool enabled) {
  std::lock_guard<std::mutex> lk(mu_);
  if (adaptiveNotchOn_ != enabled) adaptiveNotch_.reset();
  adaptiveNotchOn_ = enabled;
}

void Receiver::start() {
  if (run_ || !engine_) return;
  run_ = true;
  thread_ = std::thread([this] { loop(); });
}

void Receiver::stop() {
  run_ = false;
  if (thread_.joinable()) thread_.join();
}

void Receiver::loop() {
  std::vector<float> buf(2048);
  while (run_) {
    size_t n = engine_->rxRing().pop(buf.data(), buf.size());
    if (n == 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(4));
      continue;
    }
    processSamples(buf.data(), n, engine_->inputRate());
  }
}

void Receiver::processSamples(const float* in, size_t n, double inRate) {
  std::lock_guard<std::mutex> lk(mu_);
  const bool muted = muted_.load();
  if (muted != mutedNow_) muteChanged(muted);
  if (muted) {
    silence_.assign(n, 0.f);   // the engines keep time on silence
    in = silence_.data();
  }
  if (!resampler_ || resamplerInRate_ != inRate) {
    resampler_ = std::make_unique<Resampler>(inRate, kInternalRate);
    resamplerInRate_ = inRate;
  }
  resampled_.clear();
  resampler_->process(in, n, resampled_);
  if (mode_ == RxMode::Rtty && cfg_.afc && cfg_.spectralAfc && !acquisitionDone_) {
    for (size_t pos = 0; pos < resampled_.size(); pos += 512)
      processInternal(resampled_.data() + pos, std::min<size_t>(512, resampled_.size() - pos));
  } else {
    processInternal(resampled_.data(), resampled_.size());
  }
}

// Keying: everything decoded from the audio before it is printed now, ahead of the
// transmitted text, instead of as the vote's hold time and the held characters run out.
// Back on receive: what the vote and the trailing filters built on the silence is dropped.
void Receiver::muteChanged(bool muted) {
  adaptiveNotch_.reset();
  if (muted) {
    if (mode_ == RxMode::Rtty) {
      voter_.finish();
      for (size_t i = 0; i < trailing_.size(); ++i) trailing_[i].finish(pendingText_[i]);
    }
    if (isOlivia(mode_)) olivia_.finish();
    if (isCw(mode_)) cw_.finish();
    flushEvents();
  } else {
    voter_.reset();
    for (auto& t : trailing_) t.reset();
    psk_.reset();
    olivia_.reset();
    cw_.reset();
    spectrum_.restart();   // the waterfall shows the band again at once, not as the silence leaves the window
  }
  mutedNow_ = muted;
}

void Receiver::finish() {
  std::lock_guard<std::mutex> lk(mu_);
  if (mode_ == RxMode::Rtty) {   // the vote was still waiting for its slowest engine on the last character
    voter_.finish();
    for (size_t i = 0; i < trailing_.size(); ++i) trailing_[i].finish(pendingText_[i]);
  }
  if (isOlivia(mode_)) olivia_.finish();
  if (isCw(mode_)) cw_.finish();
  flushEvents();
}

void Receiver::setNotches(const std::vector<double>& freqsHz, double bwHz) {
  std::lock_guard<std::mutex> lk(mu_);
  notchFreqs_ = freqsHz;
  notchFilters_.clear();
  for (double f : freqsHz)
    if (f > 50 && f < kInternalRate / 2 - 50) notchFilters_.push_back(Biquad::notch(f, bwHz, kInternalRate));
}

std::vector<double> Receiver::notches() const {
  std::lock_guard<std::mutex> lk(mu_);
  return notchFreqs_;
}

void Receiver::processInternal(const float* inConst, size_t n) {
  const float* in = inConst;
  if (!notchFilters_.empty()) {
    filtered_.assign(inConst, inConst + n);
    for (auto& f : notchFilters_)
      for (size_t i = 0; i < n; ++i) filtered_[i] = f.process(filtered_[i]);
    in = filtered_.data();
  }
  if (adaptiveNotchOn_ && mode_ == RxMode::Rtty) {
    if (in != filtered_.data()) filtered_.assign(in, in + n);
    for (auto& sample : filtered_) sample = adaptiveNotch_.process(sample);
    in = filtered_.data();
  }
  if (isCw(mode_)) {
    // Not the silence of a transmission: the decoder measures its signals against the
    // noise, and what it heard before keying was printed then (muteChanged).
    if (!mutedNow_) {
      cw_.process(in, n);
      cwScope_.process(in, n);
    }
  } else if (isPsk(mode_)) {
    psk_.process(in, n);   // samplePos_ is the RTTY engines' clock and stands still with them
    if (skimmerOn_) pskSkimmer_.process(in, n);
  } else if (isOlivia(mode_)) {
    olivia_.process(in, n);
  } else {
    bank_.process(in, n);
    if (tubeOn_) tube_.process(in, n);
    samplePos_ += n;
    voter_.advance(samplePos_);
    double charSamples = cfg_.params.charPeriod() * kInternalRate;
    for (size_t i = 0; i < trailing_.size(); ++i) trailing_[i].idle(samplePos_, charSamples, pendingText_[i]);
    if (skimmerOn_) skimmer_.process(in, n);
  }
  if (spectrum_.process(in, n, spectrumDb_)) {
    if (mode_ == RxMode::Rtty && cfg_.afc && cfg_.spectralAfc && !acquisitionDone_ && !mutedNow_) {
      double offset = 0;
      if (findRttyOffset(spectrumDb_, spectrum_.binHz(), cfg_.params, cfg_.afcRangeHz, offset)) {
        if (acquisitionStable_ && std::fabs(offset - acquisitionOffset_) <= 2 * spectrum_.binHz())
          ++acquisitionStable_;
        else
          acquisitionStable_ = 1;
        acquisitionOffset_ = offset;
        if (acquisitionStable_ >= 3) {
          for (size_t i = 0; i < bank_.size(); ++i)
            bank_.slot(i).demod->setAfcOffset(offset);
          acquisitionDone_ = true;
        }
      } else {
        acquisitionStable_ = 0;
      }
    }
    if (skimmerOn_ && isPsk(mode_)) pskSkimmer_.scan(spectrumDb_, spectrum_.binHz());
    if (events_) events_->push(SpectrumEvent{spectrumDb_, spectrum_.binHz()});
  }
  samplesSinceStatus_ += n;
  if (samplesSinceStatus_ >= static_cast<size_t>(kInternalRate / 25)) {  // 25 Hz
    samplesSinceStatus_ = 0;
    flushEvents();
  }
}

void Receiver::flushEvents() {
  if (!events_) return;
  if (mutedNow_) {   // decoded from the silence while transmitting: not reception
    for (auto& t : pendingText_) t.clear();
    { std::vector<ScopePoint> unseen; tube_.take(unseen); }
    if (skimmerOn_) skimmer_.collect([](double, float, const std::string&) {});
    if (skimmerOn_) pskSkimmer_.collect([](double, float, const std::string&) {});
  }
  for (size_t i = 0; i < pendingText_.size(); ++i) {
    if (!pendingText_[i].empty()) {
      events_->push(RxTextEvent{static_cast<int>(i), pendingText_[i]});
      pendingText_[i].clear();
    }
  }
  if (isAudioMode(mode_)) {
    if (isPsk(mode_)) {
      std::vector<ScopePoint> pts;
      psk_.takeScope(pts);
      if (!pts.empty()) events_->push(ScopeEvent{kStatusSlot, std::move(pts)});
      if (skimmerOn_)
        pskSkimmer_.collect([this](double hz, float q, const std::string& t) {
          std::string text;   // as the primary pane takes it
          for (char c : t)
            if ((c >= 32 && c < 127) || c == '\n' || c == '\r') text.push_back(c);
          if (!text.empty()) events_->push(SkimmerTextEvent{hz, q, text});
        });
    } else if (isOlivia(mode_)) {
      ToneEvent tones;
      tones.margin = OliviaDemod::kToneMargin;
      olivia_.toneLevels(tones.levels);
      events_->push(std::move(tones));
    }
    const DemodStatus audioStatus = isCw(mode_) ? cw_.status() : isOlivia(mode_) ? olivia_.status() : psk_.status();
    if (isCw(mode_)) {
      // The scope looks where the decoder has the station, not where the cursor is.
      cwScope_.setTone(cwCfg_.toneHz + audioStatus.afcOffsetHz);
      std::vector<ScopePoint> pts;
      cwScope_.take(pts);
      if (!pts.empty()) events_->push(ScopeEvent{kStatusSlot, std::move(pts)});
    }
    events_->push(DemodStatusEvent{kStatusSlot, audioStatus, afcEpoch_.load()});
    if (engine_) events_->push(LevelEvent{engine_->inputPeak(), engine_->inputOverruns()});
    return;
  }
  if (skimmerOn_)
    skimmer_.collect([this](double hz, float q, const std::string& t) { events_->push(SkimmerTextEvent{hz, q, t}); });
  for (size_t i = 0; i < bank_.size(); ++i) {
    if (!bank_.slot(i).enabled) continue;
    std::vector<ScopePoint> pts;
    bank_.slot(i).demod->takeScope(pts);
    // The tuning scope shows the tube's circuits in place of the first engine's filters.
    if (tubeOn_ && static_cast<int>(i) == kStatusSlot) { pts.clear(); tube_.take(pts); }
    if (!pts.empty()) events_->push(ScopeEvent{static_cast<int>(i), std::move(pts)});
    const DemodStatus st = bank_.slot(i).demod->status();
    if (static_cast<int>(i) == kStatusSlot) tube_.setOffset(st.afcOffsetHz);
    events_->push(DemodStatusEvent{static_cast<int>(i), st, afcEpoch_.load()});
  }
  if (engine_) events_->push(LevelEvent{engine_->inputPeak(), engine_->inputOverruns()});
}

}  // namespace gtty
