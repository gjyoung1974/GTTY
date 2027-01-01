// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// TX pipeline: text -> Baudot codes -> one of several keying back ends
// (AFSK audio, FSK via UART / DTR / RTS, the rig's own CAT text keyer, or a TinyFSK adapter),
// with PTT sequencing through Hamlib. In PSK and Olivia the text goes out as audio
// (Varicode on a carrier, or Olivia's tones), whatever keying method RTTY uses. CW goes
// out through the rig's own keyer over CAT, through a K1EL WinKeyer, or as a keyed audio tone.
#pragma once
#include <functional>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "core/audio/audio_engine.h"
#include "core/baudot.h"
#include "core/events.h"
#include "core/modem/cw.h"
#include "core/modem/modem_mode.h"
#include "core/modem/olivia_modulator.h"
#include "core/modem/psk_modulator.h"
#include "core/modem/rtty_modulator.h"
#include "core/rig/fsk_keyer.h"
#include "core/rig/rig_control.h"
#include "core/rtty_params.h"

namespace gtty {

class TinyFskKeyer;
class WinKeyer;

struct TxConfig {
  enum class Method { Afsk, FskUart, FskDtr, FskRts, CatText, TinyFsk };
  Method method = Method::Afsk;
  std::string fskDevice;      // serial port for FSK keying
  bool fskInvert = false;
  bool tinyfskPtt = false;   // true = use TinyFSK hardware PTT instead of CAT/flrig
  bool diddle = true;         // send LTRS when idle during TX
  float afskLevel = 0.5f;     // 0..1
  float pskLevel = 0.5f;      // 0..1, PSK and Olivia: they want less drive than RTTY (no ALC action)
  bool pttViaRig = true;      // key PTT through the rig backend (CAT, or DTR/RTS on the rig's port); else VOX / external
  std::string txMode;         // rig mode to select on TX start (empty = leave)
  std::string pskTxMode;      // the same for PSK and Olivia, which need USB or a data mode
  int pskPreamble = 32;       // PSK: phase reversals before the text, for the far end to lock on
  int pskPostamble = 32;      // PSK: symbols of steady carrier after it, which close its squelch
  bool oliviaEdgeTones = true;   // Olivia: the two tones at the band edges before and after the text
  int ltrsPreamble = 2;       // LTRS characters before the text
  // RTTY: once a line being sent is this many characters long, the next space goes out
  // as a line end (CR LF). 0 = send the text as it is.
  int wrapColumn = 0;
  int pttLeadMs = 100;        // delay between PTT on and first character
  // How long to wait for the rig backend to confirm PTT once the command has gone out,
  // before carrying on without the confirmation. A rig answers its own CAT command well
  // inside this. flrig keys the rig at once and then confirms the change with it before
  // answering, and with an IC-7600 the audio started a second late (issue #94): all of
  // it carrier with nothing on it.
  int pttAckWaitMs = 50;
  // TX monitor for the FSK / CAT keying methods: an AFSK copy of what is being
  // keyed is played on the output device at this level (0 = off).
  float monitorLevel = 0.f;
  // CW identifier. AFSK: keyed tone at cwIdToneHz (0 = mark tone). Other
  // methods: the rig's PTT is keyed, which sends the mark carrier in RTTY mode.
  bool cwIdAtEnd = false;     // append the ID to every transmission
  std::string cwIdText;       // usually the station callsign
  double cwIdWpm = 20;
  double cwIdToneHz = 0;
  // The CW mode. Rig: the text goes to the rig's keyer over CAT (Hamlib send_morse), with
  // the rig in CW. Audio: a keyed tone at the cursor's pitch, for a rig on a sideband.
  // WinKeyer: the text goes to a K1EL WinKeyer on a serial port, which keys the rig's key line.
  enum class CwMethod { Rig, Audio, WinKeyer };
  CwMethod cwMethod = CwMethod::Rig;
  std::string cwKeyerDevice;  // the WinKeyer's serial port
  double cwWpm = 20;          // sending speed; with the rig's keyer, set on the rig as each transmission starts
  std::string cwTxMode;       // rig mode to select on TX start in CW (empty = leave)
  int tuneTimeoutSec = 10;    // Tune (steady mark) switches off by itself after this
};

class Transmitter : private TxSource {
 public:
  Transmitter(AudioEngine* engine, RigControl* rig, EventQueue* events);
  // Called with true just before keying and with false as the command to unkey goes out, on
  // the thread that keys: for muting the receiver without waiting for the PttEvent to be
  // handled. With a rig that is a thread of the transmitter's own, so set it before the
  // first transmission and do no more in it than set a flag.
  std::function<void(bool on)> onPtt;
  ~Transmitter();

  bool configure(const TxConfig& cfg, const RttyParams& params, std::string& err);
  const TxConfig& config() const { return cfg_; }
  void setParams(const RttyParams& p);
  // Any of the modes. A transmission in progress is aborted.
  void setMode(ModemMode m);
  ModemMode mode() const { return mode_; }
  // The CW sending speed, without configuring anew: from the next character on, also while sending.
  void setCwWpm(double wpm);
  void setPskCarrier(double hz);   // audio frequency of the PSK carrier, or of the middle of Olivia's band
  // The transmitter is on the lower sideband: Olivia's tones and QPSK's quarter turns go
  // out the other way round. Takes effect with the next transmission.
  void setAudioReverse(bool lowerSideband);

  void sendText(const std::string& text);  // queues (may be called before startTx)
  void startTx();
  void stopTx();    // graceful: finish the queue, then PTT off
  void abortTx();   // immediate
  void cancelPending();  // drop everything queued but not yet started; follow with stopTx()
  bool transmitting() const { return txOn_.load(); }
  // Returns when everything asked of the rig so far has been done: the end of a
  // transmission leaves PTT off and the mode restore with the rig thread (issue #98).
  // Call it before closing the rig.
  void waitForRig();
  bool stopping() const { return stopping_.load(); }
  size_t pending() const;

  // Tune: key the transmitter with a steady mark (no diddle, no text) until
  // stopTx()/abortTx() or the time-out. Returns false while transmitting text, and in CW
  // through the rig's keyer, which has no steady carrier to give (a WinKeyer holds its key down).
  bool startTune();
  bool tuning() const { return tuning_.load(); }
  // Send the CW identifier: appended to the current transmission, or sent as
  // a transmission of its own when idle.
  void sendCwId();
  bool sendingCwId() const { return cwActive_.load(); }
  bool monitorActive() const;

  // Call periodically (~50 ms) from the owner thread: drives graceful stop,
  // echo and CAT text pacing.
  void tick();

 private:
  void generate(float* out, size_t n) override;  // TxSource (audio thread)
  void setPtt(bool on);
  void keyRig();                 // TX mode and PTT on: returns when the rig is keyed or pttAckWaitMs after the command
  void unkeyRig();               // PTT off and the mode back: returns at once
  void askRig(std::function<void()> job);   // run `job` on the rig thread, after those before it
  void rigLoop();
  // Whether gtty keys PTT at all. A line on a serial port of its own (Preferences → Rig)
  // is always keyed: naming the port is the instruction, and "through the rig" does not
  // describe it. That option decides only about PTT through the rig backend.
  bool keysPtt() const;
  void echoCode(uint8_t code);
  void pumpCatText();
  bool keyedCwId() const;        // CW ID goes out by keying PTT (non-AFSK methods)
  bool cwIdPossible() const;
  bool cwReady();                // CW through a keyer has the keyer to send it, or a message says why not
  bool cwViaRig() const { return isCw(mode_) && cfg_.cwMethod == TxConfig::CwMethod::Rig; }
  bool cwViaWinKeyer() const { return isCw(mode_) && cfg_.cwMethod == TxConfig::CwMethod::WinKeyer; }
  // The rig's keyer keys the transmitter itself, through break-in, and PTT is left alone.
  bool rigKeysItself() const { return cwViaRig() && rig_ && rig_->keyerPlaysMessages(); }
  bool cwKeyer() const { return cwViaRig() || cwViaWinKeyer(); }   // a keyer makes the code, not gtty
  void stopKeyerText();          // the keyer of the CAT text path drops what it has been given
  double cwSpeed() const;        // the speed the rig's keyer is sending at
  bool tinyFskReady();           // the TinyFSK adapter can send, or a message says why not
  bool psk() const { return isPsk(mode_); }
  // The text goes out as audio from a text modulator: PSK, Olivia, and CW as a keyed tone.
  bool audio() const { return isAudioMode(mode_) && !cwKeyer(); }
  // The modulator of the audio mode in use.
  TextModulator& textMod() { return isCw(mode_) ? static_cast<TextModulator&>(cwMod_) : isOlivia(mode_) ? static_cast<TextModulator&>(olivia_) : psk_; }
  const TextModulator& textMod() const { return const_cast<Transmitter*>(this)->textMod(); }
  // The keying method in use: PSK and Olivia are audio whatever RTTY is keyed with, and CW
  // is audio or a keyer's (the rig's, a WinKeyer), which takes its text as the CAT text method's does.
  TxConfig::Method method() const { return audio() ? TxConfig::Method::Afsk : cwKeyer() ? TxConfig::Method::CatText : cfg_.method; }
  const std::string& rigTxMode() const { return isCw(mode_) ? cfg_.cwTxMode : audio() ? cfg_.pskTxMode : cfg_.txMode; }
  void attachAudio();            // make this the sound card's TX source at its sample rate
  void beginCwId();
  void finishTx();               // idle; PTT off and the rig's mode are left with the rig thread

  AudioEngine* engine_;
  RigControl* rig_;
  EventQueue* events_;
  TxConfig cfg_;
  RttyParams params_;
  RttyModulator mod_;
  ModemMode mode_ = ModemMode::Rtty;
  PskModulator psk_;
  OliviaModulator olivia_;
  CwModulator cwMod_;
  std::atomic<int> rigKeyWpm_{0};         // the rig keyer's own speed, when it would not take ours
  double pskCarrier_ = 1500.0;
  std::string activeTxMode_;              // the rig mode this transmission selected, to undo it
  CwTone cw_;
  FskKeyer keyer_;
  std::unique_ptr<TinyFskKeyer> tinyfsk_;   // the TinyFSK method's adapter, while its port is open
  std::unique_ptr<WinKeyer> winkeyer_;      // CW's WinKeyer, while its port is open
  std::string wrapLines(const std::string& text);
  int txColumn_ = 0;   // characters sent on the line so far, for wrapColumn
  BaudotEncoder encoder_;
  BaudotDecoder echoDecoder_;
  std::atomic<bool> txOn_{false};
  std::atomic<bool> stopping_{false};
  std::atomic<bool> tuning_{false};
  std::atomic<bool> cwActive_{false};     // CW ID phase in progress
  std::atomic<bool> cwKeyDone_{true};     // PTT-keyed CW ID thread finished
  bool cwRequested_ = false;              // ID requested for the end of this transmission
  bool sentText_ = false;                 // something other than the preamble went out
  std::thread cwThread_;
  // What a transmission asks of the rig (TX mode, PTT on, PTT off, the mode back) runs on
  // one thread, in the order asked. A backend can take a second to answer any of them,
  // and the owner thread, which also draws the window, must not wait that long. The
  // thread runs while there is a rig; the destructor lets it finish what is queued.
  struct Keying { bool issued = false, done = false; };   // one PTT on: command out, backend answered (rigMu_)
  std::thread rigThread_;
  std::mutex rigMu_;
  std::condition_variable rigCv_;
  std::deque<std::function<void()>> rigJobs_;   // rigMu_
  bool rigBusy_ = false;                  // a job is running (rigMu_)
  bool rigQuit_ = false;                  // rigMu_
  std::chrono::steady_clock::time_point txStart_;
  std::chrono::steady_clock::time_point lastTxActivity_;
  std::chrono::steady_clock::time_point drainedAt_{};  // when the queue was first seen empty while stopping

  mutable std::mutex catMu_;
  std::string catPending_;
  std::chrono::steady_clock::time_point catBusyUntil_;
  std::string savedMode_;                 // the rig's mode before the transmission (rig thread only)
  bool breakInSet_ = false;               // break-in was off and this transmission turned it on (rig thread only)
};

}  // namespace gtty
