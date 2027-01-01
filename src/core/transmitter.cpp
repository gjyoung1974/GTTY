// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/transmitter.h"
#include "core/rig/tinyfsk_keyer.h"
#include "core/rig/winkeyer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace gtty {
static void warnUnsupportedTinyFskBaud(EventQueue* events, double baud) {
  int b = static_cast<int>(baud);
  if (b != 45 && b != 50 && b != 75 && events) {
    events->push(MessageEvent{
        "TinyFSK does not support " + std::to_string(b) +
            " baud (supported: 45, 50, 75). Switch to AFSK or FSK RTS.",
        true});
  }
}

Transmitter::Transmitter(AudioEngine* engine, RigControl* rig, EventQueue* events)
    : engine_(engine), rig_(rig), events_(events), mod_(48000.0, params_) {
  keyer_.onCodeSent = [this](uint8_t c) { echoCode(c); };
  if (rig_) rigThread_ = std::thread([this] { rigLoop(); });
}

Transmitter::~Transmitter() {
  abortTx();
  tinyfsk_.reset();   // closing it ends what the adapter may still be sending
  winkeyer_.reset();
  if (cwThread_.joinable()) cwThread_.join();
  // The rig thread ends when it has done what is queued: PTT off still reaches the rig.
  { std::lock_guard<std::mutex> lk(rigMu_); rigQuit_ = true; }
  rigCv_.notify_all();
  if (rigThread_.joinable()) rigThread_.join();
}

bool Transmitter::monitorActive() const {
  // The monitor is an AFSK copy of RTTY: in CW the rig has its own sidetone.
  return !isCw(mode_) && method() != TxConfig::Method::Afsk && cfg_.monitorLevel > 0.f && engine_ && engine_->outputOpen();
}

bool Transmitter::keyedCwId() const { return method() != TxConfig::Method::Afsk; }

bool Transmitter::configure(const TxConfig& cfg, const RttyParams& params, std::string& err) {
  if (txOn_) abortTx();
  cfg_ = cfg;
  params_ = params;
  mod_.setParams(params_);
  mod_.setAmplitude(cfg_.method == TxConfig::Method::Afsk ? cfg_.afskLevel : cfg_.monitorLevel);
  mod_.setIdleMode(cfg_.diddle ? RttyModulator::Idle::Diddle : RttyModulator::Idle::Mark);
  psk_.setAmplitude(cfg_.pskLevel);
  olivia_.setAmplitude(cfg_.pskLevel);
  olivia_.setEdgeTones(cfg_.oliviaEdgeTones);
  cwMod_.setAmplitude(cfg_.pskLevel);
  cwMod_.setWpm(cfg_.cwWpm);
  encoder_.setVariant(params_.variant);
  encoder_.setUnshiftOnSpace(params_.unshiftOnSpace);
  echoDecoder_.setVariant(params_.variant);
  echoDecoder_.setUnshiftOnSpace(params_.unshiftOnSpace);
  keyer_.close();
  if (cfg_.method == TxConfig::Method::TinyFsk) {
    // An adapter that is open stays open: opening the port resets an Arduino, which is
    // then deaf for a second or two.
    if (tinyfsk_ && tinyfsk_->isOpen() && !tinyfsk_->failed() && tinyfsk_->device() == cfg_.fskDevice) {
      tinyfsk_->setParams(params_, cfg_.fskInvert);
    } else {
      tinyfsk_ = std::make_unique<TinyFskKeyer>();
      tinyfsk_->onCharsSent = [this](const std::string& s) {
        if (events_) events_->push(TxEchoEvent{s});
      };
      if (!tinyfsk_->open(cfg_.fskDevice, params_, cfg_.fskInvert, err)) {
        tinyfsk_.reset();
        err = "TinyFSK: " + err;
        return false;
      }
    }
    warnUnsupportedTinyFskBaud(events_, params_.baud);
  } else {
    tinyfsk_.reset();
  }
  // The WinKeyer stays open over a change of other settings: opening it takes a moment. A
  // keyer that is not there does not stop RTTY from being configured: CW says so when keyed.
  if (cfg_.cwMethod == TxConfig::CwMethod::WinKeyer && !cfg_.cwKeyerDevice.empty()) {
    if (!(winkeyer_ && winkeyer_->isOpen() && !winkeyer_->failed() && winkeyer_->device() == cfg_.cwKeyerDevice)) {
      winkeyer_ = std::make_unique<WinKeyer>();
      winkeyer_->onCharsSent = [this](const std::string& s) {
        if (events_) events_->push(TxEchoEvent{s});
      };
      std::string werr;
      if (!winkeyer_->open(cfg_.cwKeyerDevice, werr)) {
        winkeyer_.reset();
        if (events_) events_->push(MessageEvent{"WinKeyer: " + werr, true});
      }
    }
  } else {
    winkeyer_.reset();
  }
  using M = TxConfig::Method;
  if (cfg_.method == M::FskUart || cfg_.method == M::FskDtr || cfg_.method == M::FskRts) {
    FskKeyer::Method km = cfg_.method == M::FskUart ? FskKeyer::Method::Uart
                        : cfg_.method == M::FskDtr ? FskKeyer::Method::Dtr : FskKeyer::Method::Rts;
    if (!keyer_.open(cfg_.fskDevice, km, params_, cfg_.fskInvert, err)) return false;
    keyer_.setDiddle(cfg_.diddle);
  }
  return true;
}

void Transmitter::setParams(const RttyParams& p) {
  params_ = p;
  if (method() == TxConfig::Method::TinyFsk && tinyfsk_) {
    tinyfsk_->setParams(params_, cfg_.fskInvert);
    warnUnsupportedTinyFskBaud(events_, params_.baud);
  }
  mod_.setParams(p);
  encoder_.setVariant(p.variant);
  encoder_.setUnshiftOnSpace(p.unshiftOnSpace);
  echoDecoder_.setVariant(p.variant);
  echoDecoder_.setUnshiftOnSpace(p.unshiftOnSpace);
  keyer_.setParams(p);
}

void Transmitter::setMode(ModemMode m) {
  if (m == mode_) return;
  if (txOn_) abortTx();
  mode_ = m;
  psk_.setBaud(pskBaud(m));
  psk_.setQpsk(isQpsk(m));
  if (isOlivia(m)) olivia_.setParams({modemInfo(m).tones, modemInfo(m).bandwidthHz, isContestia(m)});
}

void Transmitter::setAudioReverse(bool lowerSideband) {
  psk_.setReverse(lowerSideband);
  olivia_.setReverse(lowerSideband);
}

void Transmitter::setCwWpm(double wpm) {
  cfg_.cwWpm = wpm;
  cwMod_.setWpm(wpm);
  const int w = static_cast<int>(std::lround(wpm));
  if (winkeyer_) winkeyer_->setSpeed(w);
  // The rig's keyer is given its speed as a transmission starts; in one, now.
  if (cwViaRig() && txOn_ && rig_) askRig([this, w] { if (rig_->isOpen()) rigKeyWpm_ = rig_->setKeySpeed(w) ? 0 : rig_->keySpeed(); });
}

void Transmitter::setPskCarrier(double hz) {
  pskCarrier_ = hz;
  psk_.setCarrier(hz);
  olivia_.setCarrier(hz);
  cwMod_.setCarrier(hz);
}

void Transmitter::attachAudio() {
  if (!engine_) return;
  const double fs = engine_->outputRate() > 0 ? engine_->outputRate() : 48000.0;
  mod_.setSampleRate(fs);
  psk_.setSampleRate(fs);
  olivia_.setSampleRate(fs);
  cwMod_.setSampleRate(fs);
  engine_->setTxSource(this);
}

size_t Transmitter::pending() const {
  if (audio()) return textMod().pending() + (textMod().sendingChar() ? 1 : 0);
  switch (method()) {
    case TxConfig::Method::Afsk: return mod_.pending() + (mod_.busy() ? 1 : 0);
    case TxConfig::Method::CatText: {
      std::lock_guard<std::mutex> lk(catMu_);
      return catPending_.size() + (cwViaWinKeyer() && winkeyer_ ? winkeyer_->pending() : 0);
    }
    case TxConfig::Method::TinyFsk: return tinyfsk_ ? tinyfsk_->pending() : 0;
    default: return keyer_.pending() + (keyer_.busy() ? 1 : 0);
  }
}

// RTTY has no line wrap of its own: a teleprinter prints a long line over itself at the
// right margin until it is sent CR LF. Once a line has reached the wrap column, the next
// space becomes the line end. The column carries over from one call to the next, since
// text comes a character at a time as it is typed.
std::string Transmitter::wrapLines(const std::string& text) {
  if (cfg_.wrapColumn <= 0) return text;
  std::string out;
  out.reserve(text.size() + 2);
  for (char c : text) {
    if (c == '\n') { txColumn_ = 0; out.push_back(c); continue; }
    if (c == '\r') { out.push_back(c); continue; }
    if (c == ' ' && txColumn_ >= cfg_.wrapColumn) { txColumn_ = 0; out.push_back('\n'); continue; }
    if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++txColumn_;   // not a further byte of a UTF-8 character
    out.push_back(c);
  }
  return out;
}

void Transmitter::sendText(const std::string& typed) {
  lastTxActivity_ = std::chrono::steady_clock::now();
  if (cwViaWinKeyer()) {
    // Queued only while keyed: the keyer sends what it is given as it gets it.
    const std::string text = winKeyerText(typed);
    if (txOn_ && winkeyer_ && !text.empty() && winkeyer_->sendText(text)) sentText_ = true;
    else if (!txOn_) { std::lock_guard<std::mutex> lk(catMu_); catPending_ += text; }
    return;
  }
  if (cwViaRig()) {
    // The rig's keyer is given what has a code, in capitals, and a line end as a word gap.
    std::lock_guard<std::mutex> lk(catMu_);
    for (char c : typed) {
      if (c == '\r') continue;
      if (c == '\n' || c == '\t') c = ' ';
      if (c != ' ' && !morseCode(c)) continue;
      catPending_.push_back(static_cast<char>(toupper(static_cast<unsigned char>(c))));
      sentText_ = true;
    }
    return;
  }
  if (audio()) {
    // Varicode and Olivia carry ASCII as typed. A line end goes out as CR LF, as fldigi sends
    // it; the CW modulator makes a word gap of it.
    for (unsigned char c : typed) {
      if (c == '\r') continue;
      if (c == '\n') textMod().queueChar('\r');
      if (textMod().queueChar(c)) sentText_ = true;
    }
    return;
  }
  const std::string text = wrapLines(typed);
  if (method() == TxConfig::Method::TinyFsk) {
    if (monitorActive()) for (uint8_t c : encoder_.encode(text)) mod_.queueCode(c);
    if (!tinyfsk_) return;
    // The adapter takes ASCII and makes the codes and shifts itself; some characters are
    // commands to it. The echo and the end of the transmission come from what it reports.
    for (char ch : tinyFskText(text))
      if (tinyfsk_->sendChar(ch)) sentText_ = true;
    return;
  }
  if (method() == TxConfig::Method::CatText) {
    if (monitorActive()) for (uint8_t c : encoder_.encode(text)) mod_.queueCode(c);
    std::lock_guard<std::mutex> lk(catMu_);
    for (char c : text) catPending_.push_back(c == '\n' ? '\r' : static_cast<char>(toupper(static_cast<unsigned char>(c))));
    sentText_ = true;
    return;
  }
  auto codes = encoder_.encode(text);
  bool monitor = monitorActive();
  for (uint8_t c : codes) {
    if (method() == TxConfig::Method::Afsk || monitor) mod_.queueCode(c);
    if (method() != TxConfig::Method::Afsk) keyer_.sendCode(c);
  }
  if (!codes.empty()) sentText_ = true;
}

bool Transmitter::keysPtt() const {
  if (method() == TxConfig::Method::TinyFsk && cfg_.tinyfskPtt) return false;
  return rig_ && (rig_->ownsPttLine() || (cfg_.pttViaRig && rig_->canPtt()));
}

// With the TinyFSK adapter keying PTT, keysPtt() is false and the rig is still given its
// TX mode and has it put back.
void Transmitter::setPtt(bool on) {
  if (!rig_) {   // VOX or external keying: there is nothing to wait for
    if (onPtt) onPtt(on);
    if (events_) events_->push(PttEvent{on});
    return;
  }
  if (on) keyRig();
  else unkeyRig();
}

void Transmitter::rigLoop() {
  std::unique_lock<std::mutex> lk(rigMu_);
  for (;;) {
    rigCv_.wait(lk, [this] { return rigQuit_ || !rigJobs_.empty(); });
    if (rigJobs_.empty()) return;
    auto job = std::move(rigJobs_.front());
    rigJobs_.pop_front();
    rigBusy_ = true;
    lk.unlock();
    job();
    lk.lock();
    rigBusy_ = false;
    rigCv_.notify_all();
  }
}

void Transmitter::askRig(std::function<void()> job) {
  { std::lock_guard<std::mutex> lk(rigMu_); rigJobs_.push_back(std::move(job)); }
  rigCv_.notify_all();
}

void Transmitter::waitForRig() {
  if (!rigThread_.joinable()) return;
  std::unique_lock<std::mutex> lk(rigMu_);
  rigCv_.wait(lk, [this] { return rigJobs_.empty() && !rigBusy_; });
}

// The rig's mode and the PTT call go to the rig thread, because the backend can return long
// after the rig has keyed, and everything the transmission starts with (the lead-in, the
// audio, the FSK keyer) waits for this to return. This returns when the PTT command has
// gone out and the backend has answered or pttAckWaitMs have passed: with a backend that
// answers promptly, when it has answered, as a plain call would. The end of the last
// transmission is ahead of this in the queue, so its PTT off reaches the rig first.
void Transmitter::keyRig() {
  auto k = std::make_shared<Keying>();
  const int keyWpm = cwViaRig() ? static_cast<int>(std::lround(cfg_.cwWpm)) : 0;
  askRig([this, k, txMode = activeTxMode_, keys = keysPtt() && !rigKeysItself(), breakIn = rigKeysItself(), keyWpm] {
    savedMode_.clear();
    if (rig_->isOpen() && !txMode.empty()) {
      savedMode_ = rig_->state().mode;
      if (savedMode_ != txMode) rig_->setMode(txMode);
    }
    // A keyer that keys the transmitter itself does it through break-in, which is put back
    // as it was found. PTT would be a bare carrier.
    breakInSet_ = breakIn && rig_->isOpen() && rig_->breakIn() == 0 && rig_->setBreakIn(true);
    // The rig's keyer at our speed, which the pacing of the text counts on. A rig that
    // does not take it is asked for its own.
    if (keyWpm > 0 && rig_->isOpen()) rigKeyWpm_ = rig_->setKeySpeed(keyWpm) ? 0 : rig_->keySpeed();
    if (onPtt) onPtt(true);
    if (events_) events_->push(PttEvent{true});
    if (keys) {
      bool ok = rig_->setPtt(true, [this, &k] {
        { std::lock_guard<std::mutex> lk(rigMu_); k->issued = true; }
        rigCv_.notify_all();
      });
      if (!ok && events_) events_->push(MessageEvent{"PTT failed: " + rig_->state().error, true});
    }
    { std::lock_guard<std::mutex> lk(rigMu_); k->done = true; }
    rigCv_.notify_all();
  });
  std::unique_lock<std::mutex> lk(rigMu_);
  rigCv_.wait(lk, [&k] { return k->issued || k->done; });
  rigCv_.wait_for(lk, std::chrono::milliseconds(cfg_.pttAckWaitMs), [&k] { return k->done; });
}

// PTT off, then the rig's mode back, on the rig thread: nothing here waits for the backend.
// The receiver is unmuted as the PTT command goes out, which is when the rig returns to
// receive, and not when the backend answers (with flrig that was a second later, issue #98).
void Transmitter::unkeyRig() {
  askRig([this, txMode = activeTxMode_, keys = keysPtt() && !rigKeysItself()] {
    bool told = false;
    auto receiving = [&] {
      told = true;
      if (onPtt) onPtt(false);
      if (events_) events_->push(PttEvent{false});
    };
    if (keys && !rig_->setPtt(false, receiving) && events_)
      events_->push(MessageEvent{"PTT failed: " + rig_->state().error, true});
    if (!told) receiving();   // nothing was keyed, or the command could not be sent
    if (breakInSet_) { breakInSet_ = false; if (rig_->isOpen()) rig_->setBreakIn(false); }
    if (rig_->isOpen() && !txMode.empty() && !savedMode_.empty() && savedMode_ != txMode) rig_->setMode(savedMode_);
  });
}

bool Transmitter::tinyFskReady() {
  if (method() != TxConfig::Method::TinyFsk) return true;
  const char* why = !tinyfsk_ ? "TinyFSK: the adapter's port is not open (Preferences → Transmit)"
                  : tinyfsk_->failed() ? "TinyFSK: the adapter's port has failed; apply Preferences → Transmit to open it again"
                  : !tinyfsk_->ready() ? "TinyFSK: the adapter is still starting; try again in a moment"
                  : nullptr;
  if (why && events_) events_->push(MessageEvent{why, true});
  return !why;
}

void Transmitter::stopKeyerText() {
  if (cwViaWinKeyer()) { if (winkeyer_) winkeyer_->clear(); }
  else if (method() == TxConfig::Method::CatText && rig_) rig_->stopText();
}

bool Transmitter::cwReady() {
  if (cwViaWinKeyer()) {
    const char* why = cfg_.cwKeyerDevice.empty() ? "WinKeyer: no serial port is set for it (Preferences → Transmit → CW)"
                    : !winkeyer_ ? "WinKeyer: the keyer's port is not open; apply Preferences → Transmit to open it again"
                    : winkeyer_->failed() ? "WinKeyer: the keyer does not answer; apply Preferences → Transmit to open it again"
                    : !winkeyer_->ready() ? "WinKeyer: the keyer is still starting; try again in a moment"
                    : nullptr;
    if (why && events_) {
      std::string e = winkeyer_ ? winkeyer_->takeError() : std::string();
      events_->push(MessageEvent{e.empty() ? why : e + ". Apply Preferences → Transmit to open it again", true});
    }
    return !why;
  }
  if (!cwViaRig() || (rig_ && rig_->isOpen())) return true;
  if (events_) events_->push(MessageEvent{"CW: the rig's keyer needs the rig connected (Preferences → Rig). Without one, send CW as an audio tone (Preferences → Transmit)", true});
  return false;
}

double Transmitter::cwSpeed() const {
  const int rigs = rigKeyWpm_.load();
  return rigs > 0 ? rigs : cfg_.cwWpm;
}

void Transmitter::startTx() {
  if (tuning_) abortTx();
  if (txOn_) {
    stopping_ = false;
    if (method() == TxConfig::Method::TinyFsk && tinyfsk_) tinyfsk_->start();   // a stop had ended it
    if (audio()) textMod().setIdleMode(TextModulator::Idle::Keepalive);   // a stop had set it to run out
    return;
  }
  // Keying the rig with an adapter that cannot send would put out a bare carrier.
  if (!tinyFskReady()) {
    if (tinyfsk_) tinyfsk_->clearQueue();
    return;
  }
  if (!cwReady()) {
    std::lock_guard<std::mutex> lk(catMu_);
    catPending_.clear();   // not kept for when there is a rig
    return;
  }
  stopping_ = false;
  sentText_ = false;
  cwRequested_ = false;
  cwActive_ = false;
  encoder_.reset();
  echoDecoder_.reset();
  txColumn_ = 0;
  activeTxMode_ = rigTxMode();
  setPtt(true);   // with a rig: its mode first, then PTT
  txStart_ = std::chrono::steady_clock::now();
  lastTxActivity_ = txStart_;
  // The adapter keys its own PTT line, if that is what keys the rig, and waits 150 ms.
  if (method() == TxConfig::Method::TinyFsk) tinyfsk_->start();
  if (cwViaRig()) {
    std::lock_guard<std::mutex> lk(catMu_);
    catBusyUntil_ = {};
  }
  if (cwViaWinKeyer()) {
    winkeyer_->setSpeed(static_cast<int>(std::lround(cfg_.cwWpm)));
    std::string typed;   // before the transmission was started
    { std::lock_guard<std::mutex> lk(catMu_); typed.swap(catPending_); }
    if (!typed.empty() && winkeyer_->sendText(typed)) sentText_ = true;
  }
  if (audio()) {
    psk_.setPreamble(cfg_.pskPreamble);
    textMod().setCarrier(pskCarrier_);
    textMod().setIdleMode(TextModulator::Idle::Keepalive);
    textMod().restart();
    attachAudio();
    txOn_ = true;
    return;
  }
  // Preamble LTRS so the far end's decoder locks before the text.
  bool monitor = monitorActive();
  if (method() != TxConfig::Method::CatText && method() != TxConfig::Method::TinyFsk) {
    for (int i = 0; i < cfg_.ltrsPreamble; ++i) {
      if (method() == TxConfig::Method::Afsk || monitor) mod_.queueCode(baudot::LTRS);
      if (method() != TxConfig::Method::Afsk) keyer_.sendCode(baudot::LTRS);
    }
  }
  if (method() == TxConfig::Method::Afsk || monitor) attachAudio();
  if (method() != TxConfig::Method::Afsk && method() != TxConfig::Method::CatText && method() != TxConfig::Method::TinyFsk) keyer_.start();
  txOn_ = true;
}

bool Transmitter::startTune() {
  if (cwViaRig()) {   // the keyer takes text, and has no steady carrier to give
    if (events_) events_->push(MessageEvent{"Tune: not available with the rig's CW keyer; use the rig's own tune", true});
    return false;
  }
  if (txOn_ && !tuning_) return false;
  if (tuning_) return true;
  if (!tinyFskReady() || !cwReady()) return false;
  stopping_ = false;
  sentText_ = false;
  cwRequested_ = false;
  activeTxMode_ = rigTxMode();
  setPtt(true);   // with a rig: its mode first, then PTT
  txStart_ = std::chrono::steady_clock::now();
  // The adapter has no steady mark: with nothing to send it idles on LTRS.
  if (method() == TxConfig::Method::TinyFsk) {
    tinyfsk_->clearQueue();
    tinyfsk_->start();
  }
  lastTxActivity_ = txStart_;
  mod_.clearQueue();
  mod_.setIdleMode(RttyModulator::Idle::Mark);
  keyer_.setDiddle(false);
  if (audio()) {   // a steady carrier: in Olivia in the middle of the band
    psk_.setPreamble(0);
    textMod().clearQueue();
    textMod().setCarrier(pskCarrier_);
    textMod().setIdleMode(TextModulator::Idle::Carrier);
    textMod().restart();
  }
  if (cwViaWinKeyer()) {
    winkeyer_->clear();
    winkeyer_->tune(true);
  }
  if (method() == TxConfig::Method::Afsk || monitorActive()) attachAudio();
  if (method() != TxConfig::Method::Afsk && method() != TxConfig::Method::CatText && method() != TxConfig::Method::TinyFsk) keyer_.start();
  tuning_ = true;
  txOn_ = true;
  return true;
}

// The CW ID of the keyed methods is the rig's PTT switched on and off. When the adapter
// keys PTT there is nothing to switch: it has no command for PTT alone. In CW the
// station's call is in the text.
bool Transmitter::cwIdPossible() const {
  return !isCw(mode_) && !(method() == TxConfig::Method::TinyFsk && cfg_.tinyfskPtt);
}

void Transmitter::sendCwId() {
  if (cfg_.cwIdText.empty()) return;
  if (isCw(mode_)) return;
  if (!cwIdPossible()) {
    if (events_) events_->push(MessageEvent{"CW ID: not available with TinyFSK hardware PTT", true});
    return;
  }
  if (tuning_) abortTx();
  if (!txOn_) {
    startTx();
    cwRequested_ = true;
    stopTx();
    return;
  }
  cwRequested_ = true;
}

void Transmitter::beginCwId() {
  double tone = cfg_.cwIdToneHz > 0 ? cfg_.cwIdToneHz : audio() ? pskCarrier_ : params_.markFreq;
  auto el = morseElements(cfg_.cwIdText, cfg_.cwIdWpm);
  float amp = audio() ? cfg_.pskLevel : method() == TxConfig::Method::Afsk ? cfg_.afskLevel : cfg_.monitorLevel;
  bool audio = method() == TxConfig::Method::Afsk || monitorActive();
  // Prepare the tone before the audio thread can see cwActive_.
  if (audio) cw_.prepare(el, engine_ && engine_->outputRate() > 0 ? engine_->outputRate() : 48000.0, tone, amp);
  cwActive_ = true;
  if (audio && engine_) engine_->setTxSource(this);
  if (keyedCwId()) {
    keyer_.stop();
    cwKeyDone_ = false;
    if (cwThread_.joinable()) cwThread_.join();
    cwThread_ = std::thread([this, el] {
      bool viaRig = keysPtt();
      for (const auto& e : el) {
        if (!cwActive_) break;
        if (viaRig) rig_->setPtt(e.on);
        std::this_thread::sleep_for(std::chrono::duration<double>(e.seconds));
      }
      if (viaRig) rig_->setPtt(false);
      cwKeyDone_ = true;
    });
  }
}

void Transmitter::finishTx() {
  if (tinyfsk_) {
    tinyfsk_->stop();
    tinyfsk_->clearQueue();
  }
  if (winkeyer_ && tuning_) winkeyer_->tune(false);
  if (engine_) engine_->setTxSource(nullptr);
  // What had started is echoed now, not with the next transmission's text. (TinyFSK: the
  // adapter has reported what it sent, and the monitor's copy is not echoed as well.)
  uint8_t started[64];
  for (size_t n; (n = mod_.takeSentCodes(started, sizeof started)) > 0;)
    for (size_t i = 0; i < n && method() != TxConfig::Method::TinyFsk; ++i) echoCode(started[i]);
  // Anything queued after the stop (e.g. during the CW ID), and the rest of a character an
  // abort cut short, must not leak into the next TX.
  mod_.reset();
  psk_.clearQueue();
  psk_.setIdleMode(TextModulator::Idle::Silence);
  olivia_.clearQueue();
  olivia_.setIdleMode(TextModulator::Idle::Silence);
  cwMod_.clearQueue();
  cwMod_.setIdleMode(TextModulator::Idle::Silence);
  keyer_.clearQueue();
  keyer_.stop();
  keyer_.setDiddle(cfg_.diddle);
  mod_.setIdleMode(cfg_.diddle ? RttyModulator::Idle::Diddle : RttyModulator::Idle::Mark);
  setPtt(false);   // with a rig: PTT off and its mode back, without waiting for either
  txOn_ = false;
  stopping_ = false;
  tuning_ = false;
  cwActive_ = false;
  cwRequested_ = false;
}

void Transmitter::stopTx() {
  if (!txOn_) return;
  if (tuning_) { abortTx(); return; }
  if (cwActive_) return;
  stopping_ = true;
  drainedAt_ = {};
  if (audio()) {
    // PSK: a stretch of steady carrier tells the far end the transmission is over; then the
    // carrier runs out. Olivia finishes its block and ends by itself.
    if (psk()) psk_.queueCarrier(cfg_.pskPostamble);
    textMod().setIdleMode(TextModulator::Idle::Silence);
    tick();
    return;
  }
  // Trailing LTRS leaves the far end in letters case.
  if (method() == TxConfig::Method::Afsk || monitorActive()) mod_.queueCode(baudot::LTRS);
  if (method() != TxConfig::Method::Afsk && method() != TxConfig::Method::CatText && method() != TxConfig::Method::TinyFsk) keyer_.sendCode(baudot::LTRS);
  tick();
}

void Transmitter::cancelPending() {
  if (!txOn_ || tuning_) return;
  psk_.clearQueue();
  olivia_.clearQueue();
  cwMod_.clearQueue();
  mod_.clearQueue();
  keyer_.clearQueue();
  { std::lock_guard<std::mutex> lk(catMu_); catPending_.clear(); if (cwViaRig()) catBusyUntil_ = {}; }
  stopKeyerText();
  // The adapter drops what it has buffered only by ending the transmission.
  if (method() == TxConfig::Method::TinyFsk && tinyfsk_) tinyfsk_->cancel();
}

void Transmitter::abortTx() {
  if (!txOn_) return;
  cwActive_ = false;
  if (cwThread_.joinable()) cwThread_.join();
  mod_.clearQueue();
  psk_.clearQueue();
  olivia_.clearQueue();
  cwMod_.clearQueue();
  keyer_.clearQueue();
  { std::lock_guard<std::mutex> lk(catMu_); catPending_.clear(); }
  stopKeyerText();
  if (tinyfsk_) tinyfsk_->abort();
  finishTx();
}

void Transmitter::tick() {
  if (!txOn_) return;
  auto now = std::chrono::steady_clock::now();
  if (method() == TxConfig::Method::TinyFsk && tinyfsk_) {
    std::string e = tinyfsk_->takeError();
    if (!e.empty() && events_) events_->push(MessageEvent{e, true});
    if (tinyfsk_->failed()) { abortTx(); return; }
  }
  if (cwViaWinKeyer() && winkeyer_) {
    std::string e = winkeyer_->takeError();
    if (!e.empty() && events_) events_->push(MessageEvent{e, true});
    if (winkeyer_->failed()) { abortTx(); return; }
  }
  if (tuning_) {
    if (cfg_.tuneTimeoutSec > 0 && now - txStart_ > std::chrono::seconds(cfg_.tuneTimeoutSec)) abortTx();
    return;
  }
  if (cwActive_) {
    bool audioDone = !(method() == TxConfig::Method::Afsk || monitorActive()) || cw_.finished();
    bool keyDone = !keyedCwId() || cwKeyDone_;
    if (audioDone && keyDone) {
      if (cwThread_.joinable()) cwThread_.join();
      finishTx();
    }
    return;
  }
  // Echo characters whose transmission has started (AFSK path).
  uint8_t codes[64];
  size_t n = mod_.takeSentCodes(codes, sizeof codes);
  for (size_t i = 0; i < n && method() != TxConfig::Method::TinyFsk; ++i) echoCode(codes[i]);
  if (audio()) {
    n = textMod().takeSentChars(codes, sizeof codes);
    if (n > 0 && events_) events_->push(TxEchoEvent{std::string(reinterpret_cast<const char*>(codes), n)});
  }

  if (method() == TxConfig::Method::CatText) pumpCatText();

  if (stopping_) {
    bool done = false;
    switch (method()) {
      case TxConfig::Method::Afsk:
        done = audio() ? textMod().pending() == 0 && !textMod().busy() : mod_.pending() == 0 && !mod_.busy();
        if (done) {
          // Let the last stop bit and the envelope ramp reach the sound card.
          if (drainedAt_ == std::chrono::steady_clock::time_point{}) drainedAt_ = now;
          if (now - drainedAt_ < std::chrono::milliseconds(120)) done = false;
        } else {
          drainedAt_ = {};
        }
        break;
      case TxConfig::Method::CatText: {
        // The WinKeyer says when it has sent what it was given.
        if (cwViaWinKeyer()) { done = !winkeyer_ || (winkeyer_->pending() == 0 && !winkeyer_->busy()); break; }
        std::lock_guard<std::mutex> lk(catMu_);
        // CW: the rig's keyer started on the text when the command reached it, not when it
        // was sent, so PTT stays a little longer than the count says.
        done = catPending_.empty() && now >= catBusyUntil_ + std::chrono::milliseconds(cwViaRig() ? 300 : 0);
        break;
      }
      case TxConfig::Method::TinyFsk: {
        // The adapter ends the transmission itself when its buffer has run out, and says so.
        // Told on every tick: text queued once the keyer has gone idle goes out as well.
        if (tinyfsk_) tinyfsk_->stop();
        done = !tinyfsk_ || (tinyfsk_->pending() == 0 && !tinyfsk_->busy());
        break;
      }
      default:
        done = keyer_.pending() == 0 && !keyer_.busy();
        break;
    }
    if (done && method() != TxConfig::Method::TinyFsk && monitorActive() && (mod_.pending() > 0 || mod_.busy())) done = false;
    if (!done) { lastTxActivity_ = now; return; }
    if ((cwRequested_ || (cfg_.cwIdAtEnd && sentText_)) && !cfg_.cwIdText.empty() && cwIdPossible()) {
      stopping_ = false;
      beginCwId();
      return;
    }
    finishTx();
  }
}

void Transmitter::pumpCatText() {
  std::lock_guard<std::mutex> lk(catMu_);
  auto now = std::chrono::steady_clock::now();
  if (cwViaWinKeyer() || catPending_.empty() || !rig_ || !rig_->isOpen()) return;
  if (cwViaRig()) {
    // The keyer's buffer is kept about a second ahead, so that it does not run dry between
    // commands, and catBusyUntil_ is when it will have sent everything given to it.
    // A keyer that plays one message at a time gets the next when the last has been sent,
    // and is given whole words, so that the pause between two messages falls in a gap.
    const bool messages = rig_->keyerPlaysMessages();
    if (now < catBusyUntil_ + std::chrono::milliseconds(messages ? 200 : -1000)) return;
    size_t n = std::min<size_t>(catPending_.size(), messages ? RigControl::kKeyerMessageMax : 24);
    if (messages && n < catPending_.size()) {
      const size_t gap = catPending_.rfind(' ', n - 1);
      if (gap != std::string::npos) n = gap + 1;
    }
    std::string chunk = catPending_.substr(0, n);
    catPending_.erase(0, chunk.size());
    if (rig_->sendText(chunk)) {
      if (events_) events_->push(TxEchoEvent{chunk});
      catBusyUntil_ = std::max(now, catBusyUntil_) +
                      std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(morseSeconds(chunk, cwSpeed())));
    } else if (events_) {
      events_->push(MessageEvent{"CW: the rig did not take the text: " + rig_->state().error, true});
    }
    return;
  }
  if (now < catBusyUntil_) return;
  // Kenwood / Elecraft KY buffers accept up to 24 characters per command.
  std::string chunk = catPending_.substr(0, 24);
  catPending_.erase(0, chunk.size());
  if (rig_->sendText(chunk)) {
    if (events_) events_->push(TxEchoEvent{chunk});
    auto ms = static_cast<long>(chunk.size() * params_.charPeriod() * 1000.0 * 0.9);
    catBusyUntil_ = now + std::chrono::milliseconds(ms);
  } else if (events_) {
    events_->push(MessageEvent{"CAT text send failed: " + rig_->state().error, true});
  }
}

void Transmitter::echoCode(uint8_t code) {
  auto ch = echoDecoder_.decode(code);
  if (ch && events_) events_->push(TxEchoEvent{std::string(1, *ch)});
}

void Transmitter::generate(float* out, size_t n) {
  // Audio thread. PTT lead-in: silence until the rig has switched.
  auto now = std::chrono::steady_clock::now();
  if (now - txStart_ < std::chrono::milliseconds(cfg_.pttLeadMs)) {
    std::fill(out, out + n, 0.f);
    return;
  }
  if (cwActive_) { cw_.generate(out, n); return; }
  if (audio()) textMod().generate(out, n);
  else mod_.generate(out, n);
}

}  // namespace gtty
