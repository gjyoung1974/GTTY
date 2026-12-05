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
#include "core/dsp/biquad.h"
#include "core/dsp/resampler.h"
#include "core/dsp/spectrum.h"
#include "core/events.h"
#include "core/modem/decoder_bank.h"
#include "core/modem/modem_mode.h"
#include "core/modem/psk_demod.h"
#include "core/modem/skimmer.h"
#include "core/modem/trailing_noise.h"
#include "core/modem/voter.h"

namespace gtty {

// What the receiver decodes. In PSK31 the RTTY engines, the vote and the Skimmer rest and
// one PSK31 decoder prints on the primary slot.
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
  // first RTTY engine, or the PSK31 decoder.
  static constexpr int kStatusSlot = 0;
  RxMode mode() const { return mode_; }
  void setMode(RxMode m);
  const PskConfig& pskConfig() const { return pskCfg_; }
  void configurePsk(const PskConfig& c);
  DemodStatus pskStatus() const;
  void setSlotEnabled(size_t slot, bool enabled, bool votes);
  // Edit one engine's configuration under the DSP lock (filter length, mode presets, ...).
  void configureSlot(size_t slot, const std::function<void(DemodConfig&)>& edit);
  // Skimmer across [loHz, hiHz] in stepHz steps; off when stepHz <= 0.
  void setSkimmer(bool on, double loHz, double hiHz, double stepHz);
  bool skimmerOn() const { return skimmerOn_; }
  void resetAfc() { std::lock_guard<std::mutex> lk(mu_); bank_.resetAfcAll(); psk_.resetAfc(); }
  // While transmitting: the audio is ignored and nothing is received. What was decoded
  // before keying is printed at once, ahead of what is sent (issue #47).
  void setMuted(bool m) { muted_.store(m); }
  // Manual notch filters (Hz, at the internal rate) applied before the decoders.
  void setNotches(const std::vector<double>& freqsHz, double bwHz = 60.0);
  std::vector<double> notches() const;

  void start();  // DSP thread pulling from engine->rxRing()
  void stop();
  bool running() const { return run_.load(); }

  // Direct injection (file decoding / tests) at `inRate`.
  void processSamples(const float* in, size_t n, double inRate);
  void flushEvents();  // emit pending text/status/scope events now

 private:
  void loop();
  void processInternal(const float* in, size_t n);

  AudioEngine* engine_;
  EventQueue* events_;
  DemodConfig cfg_;
  DecoderBank bank_;
  Voter voter_;
  RxMode mode_ = RxMode::Rtty;
  PskConfig pskCfg_;
  Psk31Demod psk_;
  // Per text slot (engines, then the vote): sets the noise after a transmission apart from its last word.
  std::vector<TrailingNoise> trailing_;
  std::vector<float> lastConfidence_;   // of each engine's latest code
  Skimmer skimmer_;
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
  std::vector<std::string> pendingText_;
  std::thread thread_;
  mutable std::mutex mu_;  // serializes configuration changes against the DSP thread
  std::atomic<bool> run_{false};
  std::atomic<bool> muted_{false};
  bool mutedNow_ = false;       // muted_ as the DSP side last acted on it
  std::vector<float> silence_;
  void muteChanged(bool muted);
  size_t samplesSinceStatus_ = 0;
};

}  // namespace gtty
