// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// RX pipeline: audio ring -> resample to the internal rate -> decoder bank
// + spectrum analyzer -> events. Runs its own DSP thread when attached to
// an AudioEngine; processSamples() lets files / tests drive it directly.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/audio/audio_engine.h"
#include "core/dsp/adaptive_notch.h"
#include "core/dsp/biquad.h"
#include "core/dsp/resampler.h"
#include "core/dsp/scope_tube.h"
#include "core/dsp/spectrum.h"
#include "core/events.h"
#include "core/dsp/cw_key_scope.h"
#include "core/modem/cw_demod.h"
#include "core/modem/decoder_bank.h"
#include "core/modem/modem_mode.h"
#include "core/modem/olivia_demod.h"
#include "core/modem/psk_demod.h"
#include "core/modem/psk_skimmer.h"
#include "core/modem/skimmer.h"
#include "core/modem/trailing_noise.h"
#include "core/modem/voter.h"

namespace gtty {

// What the receiver decodes. In PSK, Olivia and CW the RTTY engines and the vote rest and one
// decoder of the mode prints on the primary slot. The Skimmer reads RTTY or, in the PSK
// modes, PSK; in Olivia it rests.
using RxMode = ModemMode;

class Receiver {
 public:
  static constexpr double kInternalRate = 12000.0;

  Receiver(AudioEngine* engine, EventQueue* events);
  ~Receiver();

  DecoderBank& bank() { return bank_; }
  const DemodConfig& config() const { return cfg_; }
  void configure(const DemodConfig& base);  // applies to all slots
  // The merged best-guess stream is reported as one more text slot after the engines.
  int voteSlot() const { return static_cast<int>(bank_.size()); }
  int primarySlot() const { return voteSlot(); }
  // The slot whose ScopeEvent and DemodStatusEvent describe the signal tuned in: the
  // first RTTY engine, or the PSK or Olivia decoder.
  static constexpr int kStatusSlot = 0;
  RxMode mode() const { return mode_; }
  void setMode(RxMode m);
  // The decoder of the audio modes: its carrier (in Olivia the middle of the band), AFC and
  // squelch go to the PSK and the Olivia decoder alike. The symbol rate is the mode's, as
  // are BPSK or QPSK and Olivia's tones and bandwidth: those in a PskConfig handed in are
  // ignored, and so is its sideband (setAudioReverse).
  const PskConfig& pskConfig() const { return pskCfg_; }
  void configurePsk(const PskConfig& c);
  const OliviaConfig& oliviaConfig() const { return oliviaCfg_; }
  // The CW decoder: the pitch of the station to read, AFC and squelch. The PSK and Olivia
  // decoder keep their own carrier.
  const CwConfig& cwConfig() const { return cwCfg_; }
  void configureCw(const CwConfig& c);
  // The receiver is on the lower sideband: Olivia's tones and QPSK's quarter turns are the
  // other way round. (BPSK does not care.)
  void setAudioReverse(bool lowerSideband);
  // Olivia: how far either side of the centre a signal is looked for (negative: a quarter
  // of the bandwidth) and how many blocks its text is held back by.
  void setOliviaOptions(double searchHz, int holdBlocks);
  // Of the PSK, Olivia or CW decoder, whichever the mode uses.
  DemodStatus audioStatus() const;
  void setSlotEnabled(size_t slot, bool enabled, bool votes);
  // Edit one engine's configuration under the DSP lock (filter length, mode presets, ...).
  void configureSlot(size_t slot, const std::function<void(DemodConfig&)>& edit);
  // Skimmer across [loHz, hiHz] in stepHz steps; off when stepHz <= 0.
  void setSkimmer(bool on, double loHz, double hiHz, double stepHz);
  bool skimmerOn() const { return skimmerOn_; }
  void resetAfc();
  // Counts the AFC resets. A DemodStatusEvent carries the count it was taken under, so that
  // one still in the queue from before a reset can be told from one after it.
  unsigned afcEpoch() const { return afcEpoch_.load(); }
  // While transmitting: the audio is ignored and nothing is received. What was decoded
  // before keying is printed at once, ahead of what is sent (issue #47).
  void setMuted(bool m) { muted_.store(m); }
  // Manual notch filters (Hz, at the internal rate) applied before the decoders.
  void setNotches(const std::vector<double>& freqsHz, double bwHz = 60.0);
  std::vector<double> notches() const;
  void setAdaptiveNotch(bool enabled);
  // RTTY ScopeEvents of kStatusSlot: from the scope's own circuits (ScopeTube), or from
  // that engine's filters.
  void setScopeTube(bool on);

  void start();  // DSP thread pulling from engine->rxRing()
  void stop();
  bool running() const { return run_.load(); }

  // Direct injection (file decoding / tests) at `inRate`.
  void processSamples(const float* in, size_t n, double inRate);
  void flushEvents();  // emit pending text/status/scope events now
  // At the end of a recording: text still held back is printed (the vote waits for its
  // slowest engine, Olivia keeps its last two blocks until two more have come).
  void finish();

 private:
  void loop();
  void processInternal(const float* in, size_t n);

  AudioEngine* engine_;
  EventQueue* events_;
  DemodConfig cfg_;
  DecoderBank bank_;
  ScopeTube tube_;   // the tuning scope's own mark and space circuits (RTTY)
  CwKeyScope cwScope_;   // and in CW the keying of the station being read
  bool tubeOn_ = true;
  Voter voter_;
  RxMode mode_ = RxMode::Rtty;
  PskConfig pskCfg_;
  PskDemod psk_;
  OliviaConfig oliviaCfg_;
  OliviaDemod olivia_;
  CwConfig cwCfg_;
  CwDemod cw_;
  // Per text slot (engines, then the vote): sets the noise after a transmission apart from its last word.
  std::vector<TrailingNoise> trailing_;
  std::vector<float> lastConfidence_;   // of each engine's latest code
  Skimmer skimmer_;
  PskSkimmer pskSkimmer_;
  void configurePskSkimmer();   // for the mode in use, or none
  bool skimmerOn_ = false;
  double skimLo_ = 300, skimHi_ = 3000, skimStep_ = 50;
  uint64_t samplePos_ = 0;
  void rebuildVoter();
  std::unique_ptr<Resampler> resampler_;
  double resamplerInRate_ = 0;
  SpectrumAnalyzer spectrum_;
  std::vector<float> resampled_, spectrumDb_, filtered_;
  std::vector<double> notchFreqs_;
  std::vector<Biquad> notchFilters_;
  bool acquisitionDone_ = false;
  int acquisitionStable_ = 0;
  double acquisitionOffset_ = 0;
  AdaptiveNotch adaptiveNotch_;
  bool adaptiveNotchOn_ = false;
  std::vector<std::string> pendingText_;
  std::thread thread_;
  mutable std::mutex mu_;  // serializes configuration changes against the DSP thread
  std::atomic<bool> run_{false};
  std::atomic<bool> muted_{false};
  std::atomic<unsigned> afcEpoch_{0};
  bool mutedNow_ = false;       // muted_ as the DSP side last acted on it
  std::vector<float> silence_;
  void muteChanged(bool muted);
  size_t samplesSinceStatus_ = 0;
};

}  // namespace gtty
