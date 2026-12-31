// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// CW (Morse) receive decoder. The work is done by the engine of cwsweep (cwsweep/ beside
// this file), which reads every keyed signal in the passband at once:
//   STFT channelizer (50 Hz wide, a frame every 5 ms) -> noise floor and detection per bin
//   -> per station: a filter matched to its dits with AFC, the likelihood of key down per
//      frame, its speed, weight and spacing fitted as it sends, and a beam search over
//      Morse patterns for the text.
// Of those stations this decoder prints one: the one nearest the tone it is tuned to,
// within the AFC range. Retuning is therefore a matter of picking another station that is
// being read already, and loses nothing of what the engine has heard.
// Nothing is printed without a station: the engine opens a channel only on a signal that
// stands out of the noise and is keyed, and this decoder waits for the channel to have
// found the speed.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "core/modem/rtty_demodulator.h"   // DemodStatus

namespace cw { class Engine; struct ChannelInfo; }

namespace gtty {

struct CwConfig {
  double toneHz = 700.0;         // audio frequency of the station to read
  double sampleRate = 12000.0;   // internal processing rate
  bool afc = true;               // read the station nearest the tone within afcRangeHz; off: within kOnToneHz
  double afcRangeHz = 50.0;
  float squelch = 0.0f;          // 0 = off .. 1 = only signals kSquelchSpanDb over the noise
};

class CwDemod {
 public:
  // Without AFC a station has to be this near the tone.
  static constexpr double kOnToneHz = 15.0;
  // The squelch setting and the quality figure span this much signal to noise (in 50 Hz).
  static constexpr double kSquelchSpanDb = 30.0;
  // The line ends when the station has not keyed for this long, or is no longer there.
  static constexpr double kNewLineSec = 4.0;
  // The audio the engine looks at.
  static constexpr double kLoHz = 150.0, kHiHz = 4000.0;

  explicit CwDemod(const CwConfig& c = CwConfig{});
  ~CwDemod();

  void configure(const CwConfig& c);
  const CwConfig& config() const { return cfg_; }
  void process(const float* in, size_t n);
  // Forget every station and what was heard of it: nothing begun before is finished after.
  void reset();
  // Print what is still held back of the station being read, at the end of a recording or
  // when the receiver is about to be keyed over. Reading goes on from a clean history.
  void finish();
  // afcOffsetHz: the station being read against the tone. quality: its signal to noise,
  // 0..1 over kSquelchSpanDb. wpm: its speed, 0 while there is no station.
  DemodStatus status() const;

  // Decoded text: upper-case letters, figures, punctuation, a space between words, a line
  // end after a pause, and the prosigns spelled out (<AR>, <SK>, <AS>, <KN>).
  std::function<void(char)> onChar;

 private:
  void build();
  bool followed(cw::ChannelInfo& out) const;   // the station being read, if there is one
  double range() const { return cfg_.afc ? cfg_.afcRangeHz : kOnToneHz; }
  void text(const cw::ChannelInfo& ch, const std::string& t);
  void put(char c);
  void endLineAfterPause();

  CwConfig cfg_;
  std::unique_ptr<cw::Engine> engine_;   // built with the first audio
  uint64_t chars_ = 0;
  size_t sinceCheck_ = 0;      // samples since the pause was last looked for
  bool atLineStart_ = true;
  bool lastSpace_ = true;
};

}  // namespace gtty
