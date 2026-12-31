// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// MainWindow: construction, the tick and its events, settings and profiles, the receive panes' text.
#include "main_window_impl.h"
#include "gtty_authors.h"
#include "log_dialog.h"

namespace gtty {

MainWindow::MainWindow(AdwApplication* app)
    : rx_(&engine_, &events_), tx_(&engine_, &rig_, &events_) {
  settings_.load();
  rig_.onState = [this](const RigState& s) { events_.push(RigStateEvent{s}); };
  tx_.onPtt = [this](bool on) { rx_.setMuted(on); };   // mute at the keying itself (issue #47)
  buildUi(app);
  applyTheme();
  applyCss();
  installActions();
  installShortcuts();
  syncControlsFromSettings();
  applyDecoderSettings();

  rebuildProfilesMenu();
  updateTitle();

  std::string err;
  if (log_.open(settings_.logDbPath, err)) openLogPath_ = settings_.logDbPath;
  else toast("Logbook: " + err);
  if (!settings_.scpPath.empty() && scp_.load(settings_.scpPath, err))
    toast("Loaded " + std::to_string(scp_.size()) + " calls from MASTER.SCP");
  loadCountryFile();
  log_.setContest(settings_.contestId, settings_.contestSince);
  updateQsoCount();

  openRadioDecoder();   // before the keyer and the PTT port: see RigDecodePort
  openAudio();
  qsyThread_ = std::thread([this] { qsyLoop(); });
  openRig();
  openGridTracker();
  openN1mm();
  deferRpcUntilFirstFrame();
  openSpotServer();
  openPskReporter();
  openSessionLog();
  openCluster();
  placeSidebar();
  setBandMapVisible(settings_.bandMapVisible);
  setModemOnly(settings_.modemOnly);
  applyRttyParams(true);
  rx_.start();
  tickId_ = g_timeout_add(33, onTick, this);
  ctx_.myCall = settings_.myCall; ctx_.myName = settings_.myName;
  ctx_.myQth = settings_.myQth; ctx_.myGrid = settings_.myGrid;
}

MainWindow::~MainWindow() {
  g_cancellable_cancel(secretCancel_);
  g_object_unref(secretCancel_);
  if (rpcFallbackId_) g_source_remove(rpcFallbackId_);
  if (rpcPaintClock_) g_signal_handler_disconnect(rpcPaintClock_, rpcPaintId_);
  rpc_.stop();
  spotServer_.stop();
  pskr_.close(static_cast<uint32_t>(g_get_real_time() / G_USEC_PER_SEC));
  fllog_.stop();
  xlog_.stop();
  uploader_.stop();
  cluster_.stop();
  if (callLookupId_) g_source_remove(callLookupId_);
  if (tickId_) g_source_remove(tickId_);
  if (sessionFile_.is_open()) { sessionFile_ << "\n=== session end " << Logbook::nowUtc() << " UTC ===\n"; sessionFile_.close(); }
  if (gt_.isOpen()) gt_.send(wsjtx::encodeClose(gt_.id()));
  tx_.abortTx();
  tx_.waitForRig();   // PTT off is with the rig thread: let it reach the rig
  rx_.stop();
  radioDecoder_.close();
  { std::lock_guard<std::mutex> lk(qsyMu_); qsyQuit_ = true; pendingQsyHz_.reset(); pendingQsyMode_.reset(); }
  qsyCv_.notify_all();
  if (qsyThread_.joinable()) qsyThread_.join();
  rig_.close();
  engine_.closeInput();
  engine_.closeOutput();
}

// ------------------------------------------------------------- runtime glue

void MainWindow::openAudio() {
  openAudioStreams();
  std::string txErr;
  TxConfig txc = settings_.tx;
  if (txc.cwIdText.empty()) txc.cwIdText = settings_.myCall;
  if (!tx_.configure(txc, activeRtty(), txErr)) toast("TX: " + txErr);
  updateWarnings();
}

void MainWindow::openAudioStreams() {
  engine_.closeInput();
  engine_.closeOutput();
  // With nothing open, PortAudio can look again for devices added since it started, such as an
  // aggregate device made in Audio MIDI Setup (macOS only; see rescanDevices).
  AudioEngine::rescanDevices();
  auto devices = AudioEngine::listDevices();
  // Finds the saved device. If it was found under a new ALSA card number, that name is saved;
  // a hw: device reached through the sound server only while PortAudio can't list it is not.
  auto find = [&](std::string& name, bool input) {
    const AudioDeviceInfo* d = findAudioDevice(devices, name, input);
    if (d && d->serverNode.empty()) name = d->name;
    return d;
  };
  // Name the device in messages as Preferences does, or what "system default" resolved to.
  auto describe = [](const AudioDeviceInfo* d, bool input) {
    return d ? "\"" + d->label(input) + "\"" : std::string("the system default device");
  };
  bool anyInput = false, anyOutput = false;
  for (const auto& d : devices) { anyInput |= d.maxInputs > 0; anyOutput |= d.maxOutputs > 0; }

  std::string problem;   // first failure, shown in the banner
  std::string err;

  const AudioDeviceInfo* in = find(settings_.inputDevice, true);
  if (!anyInput) {
    problem = "No audio input devices found. Nothing can be decoded until one is available.";
  } else if (!engine_.openInput(in ? in->index : -1, 0, settings_.inputChannel, err, in ? in->serverNode : "")) {
    problem = "Audio input failed on " + describe(in, true) + ": " + err +
              ". Nothing is being decoded.";
  } else if (!settings_.inputDevice.empty() && !in) {
    toast("Audio input device \"" + settings_.inputDevice + "\" not found; using the system default");
  }
  inputLabel_ = describe(in, true);

  const AudioDeviceInfo* out = find(settings_.outputDevice, false);
  if (!anyOutput) {
    if (problem.empty()) problem = "No audio output devices found. AFSK transmit and the monitor are unavailable.";
  } else if (!engine_.openOutput(out ? out->index : -1, 0, err, out ? out->serverNode : "", settings_.outputChannel)) {
    if (problem.empty())
      problem = "Audio output failed on " + describe(out, false) + ": " + err +
                ". AFSK transmit and the monitor are unavailable.";
  } else if (!settings_.outputDevice.empty() && !out) {
    toast("Audio output device \"" + settings_.outputDevice + "\" not found; using the system default");
  }
  if (!problem.empty())
    problem += " Choose another device in Preferences → Audio. On a PipeWire system the pipewire-alsa "
               "package must be installed for the default and pipewire devices to work.";
  showAudioProblem(problem);
  // Opening is not the same as receiving: watch the input until audio arrives (issue #91).
  inputWarned_ = false;
  inputRestarts_ = 0;
  inputRestartedAt_ = 0;
  inputOpenedAt_ = problem.empty() && engine_.inputOpen() ? g_get_monotonic_time() : 0;
}

void MainWindow::checkAudioDevices() {
  const uint64_t n = AudioEngine::deviceChanges();
  if (n != deviceChangesSeen_) {
    deviceChangesSeen_ = n;
    devicesChangedAt_ = g_get_monotonic_time();
    return;
  }
  // A card that re-enumerates leaves the list and comes back: wait until the list has been
  // still for a moment, and never cut a transmission off.
  if (devicesChangedAt_ == 0 || g_get_monotonic_time() - devicesChangedAt_ < 1500 * 1000 || tx_.transmitting()) return;
  const int64_t now = g_get_monotonic_time();
  devicesChangedAt_ = 0;
  // A card that drops off the bus each time it is opened would have gtty reopen it forever:
  // the codec in a Yaesu FT-710 does at 48 kHz with input and output both open. After three
  // reopenings in 30 s, stop and say so; the next change after a quiet 30 s is acted on again.
  if (now - reopenWindowAt_ > 30 * G_USEC_PER_SEC) { reopenWindowAt_ = now; reopenCount_ = 0; }
  if (++reopenCount_ > 3) {
    if (reopenCount_ == 4)
      showAudioProblem("The sound card keeps dropping off USB and coming back, so audio was not reopened again. "
                       "Set the card to 44.1 kHz (Audio MIDI Setup on macOS), then reopen Preferences → Audio.");
    return;
  }
  // The streams only: reopening the keyer and PTT ports as well would toggle their lines.
  openAudioStreams();
  updateWarnings();
  toast("Sound devices changed: audio reopened on " + inputLabel_);
}

void MainWindow::openRadioDecoder() {
  radioDecoder_.close();
  if (!settings_.radioDecoderEnabled) return;
  const std::string& dev = settings_.radioDecoderDevice;
  if (dev.empty()) { toast("Radio decoder: no serial device set (Preferences → Decoders)"); return; }
  // UART FSK sends 5-bit characters at the RTTY speed from this port; it cannot also
  // be read at the radio's decode speed. Keying on DTR or RTS shares the port happily.
  if (settings_.tx.method == TxConfig::Method::FskUart && settings_.tx.fskDevice == dev) {
    toast("Radio decoder: " + dev + " is the UART FSK port and cannot be read as well; key FSK on DTR or RTS to share it");
    return;
  }
  // The TinyFSK adapter is written to and read at its own speed.
  if (settings_.tx.method == TxConfig::Method::TinyFsk && settings_.tx.fskDevice == dev) {
    toast("Radio decoder: " + dev + " is the TinyFSK adapter's port and cannot be read as well");
    return;
  }
  if (settings_.rig.enabled && settings_.rig.device == dev) {
    toast("Radio decoder: " + dev + " is the rig control port; the radio prints its decoder on another one");
    return;
  }
  int slot = radioSlot();
  radioDecoder_.onText = [this, slot](const std::string& text) { events_.push(RxTextEvent{slot, text}); };
  radioDecoder_.onError = [this](const std::string& why) { events_.push(MessageEvent{"Radio decoder " + why, true}); };
  std::string err;
  if (!radioDecoder_.open(dev, settings_.radioDecoderBaud, err)) toast("Radio decoder " + err);
}

void MainWindow::openRig() {
  tx_.waitForRig();   // what the last transmission left with the rig thread goes to the rig it keyed
  rig_.close();
  rigState_ = RigState{};
  updateFreqDisplay(rigState_);
  std::string err;
  // A PTT line on its own serial port is keyed whether or not rig control is on, or works.
  if (!rig_.openPttPort(settings_.rig, err)) toast("PTT port " + err);
  if (!settings_.rig.enabled) return;
  if (!rig_.open(settings_.rig, err)) { toast("Rig: " + err); updateRigControls(); return; }
  rigHasIfShift_ = rig_.hasIfShift();
  if (settings_.rigFilterHz > 0 && !rig_.setWidth(settings_.rigFilterHz)) toast("Rig filter: " + rig_.state().error);
  updateRigControls();
}

void MainWindow::applyRttyParams(bool resetAfc) {
  DemodConfig c = rx_.config();
  const RttyParams active = activeRtty();
  sidebandSwapped_ = sidebandSwap();
  c.params = active;
  c.afc = settings_.afc;
  c.spectralAfc = settings_.spectralAfc;
  c.atc = settings_.atc;
  c.afcRangeHz = settings_.afcRangeHz;
  c.squelch = settings_.squelch;
  rx_.configure(c);
  rx_.setAdaptiveNotch(settings_.adaptiveNotch);
  rx_.setScopeTube(settings_.scopeStyle == 0);
  scope_.setStyle(settings_.scopeStyle == 0 ? XyScope::Style::Tube : XyScope::Style::Lines);
  // AFC starts again from the tones as set: what it had followed is no longer true, for
  // the carrier a logger reads back (modem.get_carrier) as for the transmit tones.
  if (resetAfc) { rx_.resetAfc(); primaryAfc_ = 0; }
  tx_.setParams(active);
  PskConfig pc = rx_.pskConfig();
  pc.carrierHz = settings_.pskCarrierHz;
  pc.afc = settings_.afc;
  pc.afcRangeHz = settings_.pskAfcRangeHz;
  pc.squelch = settings_.squelch;
  rx_.configurePsk(pc);
  CwConfig cc = rx_.cwConfig();
  cc.toneHz = settings_.cwToneHz;
  cc.afc = settings_.afc;
  cc.afcRangeHz = kCwWidthHz / 2;
  cc.squelch = settings_.squelch;
  rx_.configureCw(cc);
  const double carrier = carrierHz();   // of the audio mode in use
  rx_.setOliviaOptions(settings_.oliviaSearchHz > 0 ? settings_.oliviaSearchHz : -1.0, settings_.oliviaHoldBlocks);
  rx_.setAudioReverse(audioLowerSideband(false));
  if (!tx_.transmitting()) tx_.setAudioReverse(audioLowerSideband(true));
  rx_.setMode(settings_.rxMode);
  if (!tx_.transmitting()) tx_.setMode(settings_.rxMode);
  if (!tx_.transmitting() || !settings_.netTx) tx_.setPskCarrier(carrier);
  wf_.setCarrierMode(audioMode());
  wf_.setHoverBand(fixedToneRtty());
  if (audioMode()) {
    wf_.setNominalTones(carrier - signalHalfWidthHz(), carrier + signalHalfWidthHz());
    wf_.setTones(carrier - signalHalfWidthHz(), carrier + signalHalfWidthHz());
  } else {
    wf_.setNominalTones(active.markFreq, active.spaceFreq());
    wf_.setTones(active.markFreq, active.spaceFreq());
  }
  wf_.setRange(settings_.waterfallLoHz, settings_.waterfallHiHz);
  wf_.setZoom(settings_.waterfallZoom);
  updateWaterfallDirection();
  updateWarnings();
  if (tonesDrop_) {
    bool prev = suppressControlEvents_;
    suppressControlEvents_ = true;
    gtk_drop_down_set_selected(GTK_DROP_DOWN(tonesDrop_), tonePresetIndex(settings_.rtty.markFreq, settings_.rtty.spaceFreq()));
    suppressControlEvents_ = prev;
  }
}

double MainWindow::tunedAudioHz() const {
  return (audioMode() ? carrierHz() : activeRtty().markFreq) + primaryAfc_;
}

void MainWindow::setWaterfallZoom(int factor) {
  settings_.waterfallZoom = factor;
  wf_.setZoom(factor);
  if (!zoomDrop_) return;
  const bool prev = suppressControlEvents_;
  suppressControlEvents_ = true;
  gtk_drop_down_set_selected(GTK_DROP_DOWN(zoomDrop_), wf_.zoom() >= 8 ? 3 : wf_.zoom() >= 4 ? 2 : wf_.zoom() >= 2 ? 1 : 0);
  suppressControlEvents_ = prev;
}

void MainWindow::setPskCarrier(double hz, bool resetAfc) {
  const double edge = 100 + signalHalfWidthHz();
  settings_.carrierFor(settings_.rxMode) = std::round(std::clamp(hz, edge, Receiver::kInternalRate / 2 - edge));
  applyRttyParams(resetAfc);
  syncCwControls();
}

// The controls and panes that belong to one mode only. The RTTY engines, their vote and
// the Skimmer rest in PSK and Olivia, where one decoder prints in the primary pane.
void MainWindow::updateModeUi() {
  const bool p = audioMode();
  gtk_widget_set_visible(rttyControls_, !p);
  gtk_widget_set_visible(atcCheck_, !p);
  gtk_widget_set_visible(revCheck_, !p);
  gtk_widget_set_visible(lockCheck_, !p);
  // The rig's CW keyer takes text: it has no steady carrier to give, and sends on the rig's own frequency.
  const bool keyer = cwViaRig();
  gtk_widget_set_sensitive(tuneButton_, !keyer);
  gtk_widget_set_visible(netCheck_, !cwKeyer());
  setTooltipIfChanged(tuneButton_, keyer ? "Not available with the rig's CW keyer: use the rig's own tune"
                                     : cw() ? "Key the transmitter with a steady tone to set the drive; switches off after the time-out set in Preferences → Transmit" : p ? "Key the transmitter with a steady carrier to set the drive: PSK and Olivia want no ALC action at all. Switches off after the time-out set in Preferences → Transmit"
                                     : "Key the transmitter with a steady mark tone to set drive and ALC; switches off after the time-out set in Preferences → Transmit");
  setTooltipIfChanged(netCheck_, p ? "Transmit where AFC has the received signal" : "Transmit on the AFC-tracked receive tones");
  scope_.setMode(cw() ? XyScope::Mode::Keying : isOlivia(settings_.rxMode) ? XyScope::Mode::Tones : p ? XyScope::Mode::Phase : XyScope::Mode::Xy);
  if (cwRow_) gtk_widget_set_visible(cwRow_, cw());
  if (imdLabel_) {
    gtk_widget_set_visible(imdLabel_, psk());
    gtk_label_set_text(GTK_LABEL(imdLabel_), "IMD —");
  }
  if (voteTitle_) gtk_label_set_text(GTK_LABEL(voteTitle_), p ? modeName() : "Best guess (vote of the engines)");
  if (engineRow_) gtk_widget_set_visible(engineRow_, !p);
  updateWaterfallDirection();
}

bool MainWindow::rigModeWrongForPsk() const {
  const std::string& m = rigState_.mode;
  if (!sendsAudio()) return false;
  return rigState_.connected && (m == "RTTY" || m == "RTTYR" || m == "CW" || m == "CWR") && audioTxMode().empty();
}

// CW through the rig's keyer or a WinKeyer with the rig, as it is or as it will be set, in
// another mode: the rig is keyed in CW only.
bool MainWindow::rigModeWrongForKeyer() const {
  auto isCwMode = [](const std::string& m) { return m == "CW" || m == "CWR"; };
  if (!cwKeyer() || !rigState_.connected) return false;
  return !isCwMode(settings_.tx.cwTxMode.empty() ? rigState_.mode : settings_.tx.cwTxMode);
}

// RTTY keyed as audio (AFSK) while the rig is, or will be put, in its FSK mode: most rigs
// take no audio there (FT-710, Icom, FlexRadio), so PTT keys and no power comes out.
bool MainWindow::rigModeWrongForAfsk() const {
  auto fsk = [](const std::string& m) { return m == "RTTY" || m == "RTTYR"; };
  if (audioMode() || settings_.tx.method != TxConfig::Method::Afsk || !rigState_.connected) return false;
  return settings_.tx.txMode.empty() ? fsk(rigState_.mode) : fsk(settings_.tx.txMode);
}

bool MainWindow::audioLowerSideband(bool tx) const {
  auto lower = [](const std::string& m) { return m == "LSB" || m == "PKTLSB"; };
  if (tx && !audioTxMode().empty()) return lower(audioTxMode());
  return rigState_.connected && lower(rigState_.mode);
}

void MainWindow::updateWarnings() {
  if (!warnBox_) return;
  std::string text, tip;
  if (audioMode() && rigModeWrongForPsk()) {
    text = "Rig in " + rigState_.mode;
    tip = std::string(modeName()) + " goes out as audio, which the rig does not take in " + rigState_.mode +
          ": set USB, LSB or a data mode on the rig, or a rig mode on TX under Preferences → Transmit → " + (cw() ? "CW" : "PSK, Olivia and Contestia");
  } else if (rigModeWrongForKeyer()) {
    const std::string m = settings_.tx.cwTxMode.empty() ? rigState_.mode : settings_.tx.cwTxMode;
    text = "Keyer in " + m;
    tip = "CW is sent by a keyer, which keys the rig in CW and not in " + m +
          ": set CW on the rig or as the rig mode on TX, or send an audio tone (Preferences → Transmit → CW)";
  } else if (rigModeWrongForAfsk()) {
    const std::string m = settings_.tx.txMode.empty() ? rigState_.mode : settings_.tx.txMode;
    text = "AFSK in " + m;
    tip = "RTTY is keyed as audio (AFSK), which most rigs do not take in " + m +
          ": PTT keys and no power comes out. Set Rig mode on TX to PKTLSB, PKTUSB, LSB or USB "
          "under Preferences → Transmit, or key true FSK";
  } else if (sendsAudio() && !engine_.outputOpen()) {
    text = "No audio output";
    tip = std::string(modeName()) + " goes out as audio and no output device is open: nothing would be sent (Preferences → Audio)";
  }
  if (text == warnText_) return;
  warnText_ = text;
  gtk_label_set_text(GTK_LABEL(warnLabel_), text.c_str());
  gtk_widget_set_tooltip_text(warnBox_, tip.empty() ? nullptr : tip.c_str());
  gtk_widget_set_visible(warnBox_, !text.empty());
}

void MainWindow::warnKeyingOnce() {
  if (keyingWarned_ || !sendsAudio() || settings_.tx.method == TxConfig::Method::Afsk) return;
  keyingWarned_ = true;
  toast(std::string(modeName()) + " goes out as audio, not by the " +
        (settings_.tx.method == TxConfig::Method::CatText ? "rig's keyer" : "FSK line") +
        " RTTY is keyed with: the rig has to take audio from the sound device, in a sideband or data mode");
}

bool MainWindow::setModem(RxMode m) {
  if (m == settings_.rxMode) return true;
  if (tx_.transmitting()) { toast("Stop transmitting first"); return false; }
  // The dial stays where it is: a signal found off its usual segment is still there. The
  // band buttons go to the new mode's frequencies from now on. (The Mode control moves the
  // dial for CW, which is not heard where the other modes are: onModemNotify().)
  settings_.rxMode = m;
  // A word or line begun in one mode is not finished by the other.
  for (auto& w : rxWord_) w.clear();
  rxLine_.clear();
  pskrRxText_.clear();
  primaryAfc_ = 0;
  applyRttyParams(true);
  syncControlsFromSettings();
  applyDecoderSettings();
  updateDupe();
  bandMapDirty_ = true;   // dupes are per mode, and so is the cluster filter
  skim_.clear();          // a station is kept by its mark in RTTY and by its carrier in PSK
  skimDirty_ = true;
  if (audioMode() && rigModeWrongForPsk())
    toast(std::string(modeName()) + " needs the rig in a sideband or data mode; it is in " + rigState_.mode);
  else warnKeyingOnce();
  return true;
}

void MainWindow::onModemNotify(GObject*, GParamSpec*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  const guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(self->modemDrop_));
  const RxMode m = sel < kModemCount ? kModemTable[sel].mode : RxMode::Rtty;
  // Into CW from the Mode control: the dial goes to the band's CW segment, unless it is
  // there already. Looked up first: the band's memory for CW takes the dial as soon as the
  // mode has changed. (A logger that changes the mode sets the frequency itself.)
  double cwDial = 0;
  if (isCw(m) && !self->cw()) {
    const std::string band = bandForFrequency(self->dialFreqHz());
    for (const BandPreset& b : self->settings_.bands)
      if (!band.empty() && b.label == band) {
        const bool remembered = b.cwLastHz > 0 && bandForFrequency(b.cwLastHz) == band;
        cwDial = b.dialForCw(self->dialFreqHz(), remembered ? b.cwLastHz : 0);
      }
  }
  if (self->setModem(m)) {
    if (cwDial > 0) self->setDial(cwDial);
    return;
  }
  self->suppressControlEvents_ = true;
  gtk_drop_down_set_selected(GTK_DROP_DOWN(self->modemDrop_), modemIndex(self->settings_.rxMode));
  self->suppressControlEvents_ = false;
}

void MainWindow::syncControlsFromSettings() {
  suppressControlEvents_ = true;
  gtk_drop_down_set_selected(GTK_DROP_DOWN(modemDrop_), modemIndex(settings_.rxMode));
  if (zoomDrop_) gtk_drop_down_set_selected(GTK_DROP_DOWN(zoomDrop_), settings_.waterfallZoom >= 8 ? 3 : settings_.waterfallZoom >= 4 ? 2 : settings_.waterfallZoom >= 2 ? 1 : 0);
  gtk_drop_down_set_selected(GTK_DROP_DOWN(baudDrop_), indexOf(kBaudValues, 4, settings_.rtty.baud));
  gtk_drop_down_set_selected(GTK_DROP_DOWN(shiftDrop_), indexOf(kShiftValues, 5, settings_.rtty.shift));
  gtk_drop_down_set_selected(GTK_DROP_DOWN(tonesDrop_), tonePresetIndex(settings_.rtty.markFreq, settings_.rtty.spaceFreq()));
  gtk_check_button_set_active(GTK_CHECK_BUTTON(afcCheck_), settings_.afc);
  gtk_check_button_set_active(GTK_CHECK_BUTTON(atcCheck_), settings_.atc);
  gtk_check_button_set_active(GTK_CHECK_BUTTON(revCheck_), settings_.rtty.reverse);
  gtk_check_button_set_active(GTK_CHECK_BUTTON(netCheck_), settings_.netTx);
  gtk_check_button_set_active(GTK_CHECK_BUTTON(lockCheck_), settings_.lockTones);
  gtk_check_button_set_active(GTK_CHECK_BUTTON(autoRxCheck_), settings_.autoRx);
  gtk_range_set_value(GTK_RANGE(squelchScale_), settings_.squelch);
  syncCwControls();
  for (size_t i = 0; i < macroButtons_.size(); ++i) {
    char lbl[64];
    snprintf(lbl, sizeof lbl, "F%zu %s", i + 1, activeMacros()[i].label.c_str());
    gtk_button_set_label(GTK_BUTTON(macroButtons_[i]), lbl);
    setTooltipIfChanged(macroButtons_[i], activeMacros()[i].text.c_str());
  }
  suppressControlEvents_ = false;
  updateModeUi();
}

// The Speed and Pitch controls under the scope, as the settings have them: the pitch moves
// with a click on the waterfall, and both with Preferences.
void MainWindow::syncCwControls() {
  if (!cwWpmSpin_ || !cwPitchSpin_) return;
  const bool prev = suppressControlEvents_;
  suppressControlEvents_ = true;
  if (gtk_spin_button_get_value(GTK_SPIN_BUTTON(cwWpmSpin_)) != settings_.tx.cwWpm)
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(cwWpmSpin_), settings_.tx.cwWpm);
  if (gtk_spin_button_get_value(GTK_SPIN_BUTTON(cwPitchSpin_)) != settings_.cwToneHz)
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(cwPitchSpin_), settings_.cwToneHz);
  suppressControlEvents_ = prev;
}

void MainWindow::onCwWpmChanged(GtkSpinButton* s, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  self->settings_.tx.cwWpm = gtk_spin_button_get_value(s);
  self->tx_.setCwWpm(self->settings_.tx.cwWpm);   // from the next character on, also while sending
}

void MainWindow::onCwPitchChanged(GtkSpinButton* s, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_ || !self->cw()) return;
  self->setPskCarrier(gtk_spin_button_get_value(s), true);
  // The tone going out follows at once, as the speed does: with Net on a retune otherwise
  // waits for the next transmission, and the control seemed to do nothing while sending.
  if (self->tx_.transmitting() && self->sendsAudio()) self->tx_.setPskCarrier(self->carrierHz());
}

void MainWindow::zeroBeat() {
  if (!cw()) return;
  constexpr double kSpanHz = 300;   // either side of the cursor: about a CW filter
  const double pitch = carrierHz();
  const double at = wf_.strongestSignalNear(pitch, kSpanHz);
  if (at < 0) { toast("Zero beat: no signal within 300 Hz of the cursor"); return; }
  const double delta = std::round(at - pitch);
  if (rig_.isOpen() && rigState_.connected && rigState_.freqHz > 0) {
    if (tx_.transmitting()) { toast("Zero beat: not while transmitting"); return; }
    if (delta == 0) { toast("Zero beat: the station is on the pitch"); return; }
    // The dial follows the station: up for one heard above the pitch (down on a lower sideband).
    queueQsy(std::round(rigState_.freqHz + (lsbLike() ? -delta : delta)));
    rx_.resetAfc();
    primaryAfc_ = 0;
    char buf[80];
    snprintf(buf, sizeof buf, "Zero beat: dial moved %+.0f Hz", lsbLike() ? -delta : delta);
    toast(buf);
    return;
  }
  setPskCarrier(at, true);   // no rig to move: the cursor, and with it the tone sent, goes to the station
}

void MainWindow::onControlChanged(GtkWidget*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  self->settings_.afc = gtk_check_button_get_active(GTK_CHECK_BUTTON(self->afcCheck_));
  self->settings_.atc = gtk_check_button_get_active(GTK_CHECK_BUTTON(self->atcCheck_));
  self->settings_.rtty.setReversed(gtk_check_button_get_active(GTK_CHECK_BUTTON(self->revCheck_)));
  self->settings_.netTx = gtk_check_button_get_active(GTK_CHECK_BUTTON(self->netCheck_));
  self->settings_.lockTones = gtk_check_button_get_active(GTK_CHECK_BUTTON(self->lockCheck_));
  self->settings_.autoRx = gtk_check_button_get_active(GTK_CHECK_BUTTON(self->autoRxCheck_));
  self->settings_.squelch = static_cast<float>(gtk_range_get_value(GTK_RANGE(self->squelchScale_)));
  self->applyRttyParams(false);
  gtk_widget_queue_draw(self->qualityBar_);
  self->updateQualityTooltip();
  self->suppressControlEvents_ = true;
  gtk_drop_down_set_selected(GTK_DROP_DOWN(self->tonesDrop_), tonePresetIndex(self->settings_.rtty.markFreq, self->settings_.rtty.spaceFreq()));
  self->suppressControlEvents_ = false;
}

void MainWindow::onControlNotify(GObject*, GParamSpec*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  self->settings_.rtty.baud = kBaudValues[gtk_drop_down_get_selected(GTK_DROP_DOWN(self->baudDrop_))];
  self->settings_.rtty.shift = kShiftValues[gtk_drop_down_get_selected(GTK_DROP_DOWN(self->shiftDrop_))];
  self->applyRttyParams(true);
  self->syncControlsFromSettings();  // tone preset may no longer match
}

void MainWindow::onTonesNotify(GObject*, GParamSpec*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  int i = static_cast<int>(gtk_drop_down_get_selected(GTK_DROP_DOWN(self->tonesDrop_)));
  if (i <= 0 || i >= static_cast<int>(tonePresets().size())) return;
  self->settings_.rtty.setTones(tonePresets()[i].mark, tonePresets()[i].space);
  self->applyRttyParams(true);
  self->syncControlsFromSettings();  // update Shift and Rev to match
}

gboolean MainWindow::onTick(gpointer p) {
  static_cast<MainWindow*>(p)->poll();
  return G_SOURCE_CONTINUE;
}

void MainWindow::poll() {
  tx_.tick();
  checkAudioDevices();
  checkInputHealth();
  gtTick();
  n1mmTick();
  pskr_.tick(static_cast<uint32_t>(g_get_real_time() / G_USEC_PER_SEC));
  Event e;
  int budget = 200;
  while (budget-- > 0 && events_.pop(e)) handle(e);
  // fldigi "^r" from a logger: return to receive once everything queued has gone
  // out. Waiting for the queue to empty (rather than stopping at once) lets a
  // second message that arrives meanwhile go out in the same transmission.
  if (rxWhenTxEmpty_ && tx_.transmitting() && !tx_.stopping() && !tx_.tuning()) {
    sendPendingTxText(true);   // "^r" ends the message: do not hold back the last word
    if (tx_.pending() == 0) stopTx();
  }
  // Auto RX: drop back to receive once everything typed or queued has gone out.
  if (tx_.transmitting() && !tx_.stopping() && settings_.autoRx && txSentAny_) {
    std::string unsent = unsentTxText();
    bool empty = unsent.empty() && tx_.pending() == 0;
    int64_t now = g_get_monotonic_time();
    int64_t delay = static_cast<int64_t>(settings_.autoRxDelaySec * G_USEC_PER_SEC);
    if (!empty && settings_.txWordMode && tx_.pending() == 0 &&
        unsent.find_first_of(" \n") == std::string::npos) {
      // Only a partial word is left: after the delay, send it rather than hang.
      if (txEmptySince_ == 0) txEmptySince_ = now;
      else if (now - txEmptySince_ > delay) { sendPendingTxText(true); txEmptySince_ = now; }
    } else if (!empty) {
      txEmptySince_ = 0;
    } else if (txEmptySince_ == 0) {
      txEmptySince_ = now;
    } else if (now - txEmptySince_ > delay) {
      stopTx();
    }
  }
  // TX -> RX transition housekeeping.
  {
    bool txOnNow = tx_.transmitting();
    if (prevTxOn_ && !txOnNow) onTxEnded();
    prevTxOn_ = txOnNow;
  }
  // Auto CQ: repeat the configured macro after each pause while nothing is going on.
  if (autoCq_ && !tx_.transmitting()) {
    int64_t now = g_get_monotonic_time();
    if (now - txEndedAt_ > static_cast<int64_t>(settings_.autoCqIntervalSec) * G_USEC_PER_SEC) {
      std::string call = gtk_editable_get_text(GTK_EDITABLE(callEntry_));
      if (!call.empty()) setAutoCq(false);
      else { txEndedAt_ = now; runMacro(settings_.autoCqMacro - 1); }
    }
  }
  if (sessionFile_.is_open()) sessionFile_.flush();
  // TX / Tune buttons reflect the transmitter (graceful stop finishing).
  bool tuning = tx_.tuning();
  bool txOn = tx_.transmitting() && !tuning;
  if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(txButton_)) != txOn ||
      gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(tuneButton_)) != tuning) {
    suppressControlEvents_ = true;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(txButton_), txOn);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tuneButton_), tuning);
    suppressControlEvents_ = false;
  }
  std::string ptt = !tx_.transmitting() ? "RX" : tuning ? "TUNE" : tx_.sendingCwId() ? "ID" : "TX";
  if (ptt != pttText_) { pttText_ = ptt; gtk_label_set_text(GTK_LABEL(pttLabel_), ptt.c_str()); }
  // Band map: rebuild at most a few times a second, age spots every 30 s.
  int64_t nowMono = g_get_monotonic_time();
  if (nowMono - spotsAgedAt_ > 30 * G_USEC_PER_SEC) { spotsAgedAt_ = nowMono; ageSpots(); }
  if (bandMapDirty_ && nowMono - bandMapRebuiltAt_ > 300000) rebuildBandMap();
  if (nowMono - skimRebuiltAt_ > 500000 && (skimDirty_ || !skim_.empty())) { ageSkim(); rebuildSkimList(); }
}

void MainWindow::handle(const Event& e) {
  if (auto* t = std::get_if<RxTextEvent>(&e)) {
    appendRx(t->slot, t->text);
  } else if (auto* s = std::get_if<SpectrumEvent>(&e)) {
    // Keyed by gtty, or by anything else the rig reports (a logger through rigctld, the rig's own keyer).
    wf_.setTransmitting(tx_.transmitting() || (rigState_.connected && rigState_.ptt));
    wf_.addSpectrum(s->db, s->binHz);
  } else if (auto* sc = std::get_if<ScopeEvent>(&e)) {
    if (sc->slot == Receiver::kStatusSlot) scope_.addPoints(sc->points);
  } else if (auto* tn = std::get_if<ToneEvent>(&e)) {
    if (isOlivia(settings_.rxMode)) scope_.setTones(tn->levels, tn->margin);
  } else if (auto* st = std::get_if<DemodStatusEvent>(&e)) {
    // Not one from before the last retune: it would bring back where AFC was on the old tones.
    if (st->slot == Receiver::kStatusSlot && st->afcEpoch == rx_.afcEpoch()) {
      primaryAfc_ = st->status.afcOffsetHz;
      char buf[64];
      if (cw() && st->status.wpm > 0)
        snprintf(buf, sizeof buf, "AFC %+.0f Hz  %.0f WPM%s", std::round(st->status.afcOffsetHz) + 0.0, std::round(st->status.wpm) + 0.0, st->status.squelched ? "  SQL" : "");
      else
        snprintf(buf, sizeof buf, "AFC %+.0f Hz%s", std::round(st->status.afcOffsetHz) + 0.0, st->status.squelched ? "  SQL" : "");
      gtk_label_set_text(GTK_LABEL(afcLabel_), buf);
      if (psk()) {
        if (st->status.imdValid) snprintf(buf, sizeof buf, "IMD %.0f dB", std::round(st->status.imdDb) + 0.0);
        else snprintf(buf, sizeof buf, "IMD —");
        if (std::strcmp(gtk_label_get_text(GTK_LABEL(imdLabel_)), buf) != 0) gtk_label_set_text(GTK_LABEL(imdLabel_), buf);
      }
      quality_ = std::clamp(st->status.quality, 0.f, 1.f);
      squelched_ = st->status.squelched;
      gtk_widget_queue_draw(qualityBar_);
      updateQualityTooltip();
      scope_.setLevels(st->status.markLevel, st->status.spaceLevel);
      if (cw()) scope_.setStation(st->status.afcOffsetHz, settings_.afc ? rx_.cwConfig().afcRangeHz : CwDemod::kOnToneHz, st->status.wpm);
      if (audioMode()) {
        const double c = carrierHz() + primaryAfc_;
        wf_.setTones(c - signalHalfWidthHz(), c + signalHalfWidthHz());
      } else {
        const RttyParams active = activeRtty();
        wf_.setTones(active.markFreq + primaryAfc_, active.spaceFreq() + primaryAfc_);
      }
    }
  } else if (auto* lv = std::get_if<LevelEvent>(&e)) {
    gtk_level_bar_set_value(GTK_LEVEL_BAR(levelBar_), std::clamp(lv->rxPeak, 0.f, 1.f));
  } else if (auto* rs = std::get_if<RigStateEvent>(&e)) {
    bool wasConnected = rigState_.connected;
    rigState_ = rs->state;
    if (auto held = qsyHold_.polled(rigState_.connected, rigState_.freqHz, QsyHold::Clock::now()))
      rigState_.freqHz = *held;
    updateFreqDisplay(rigState_);
    if (rigState_.widthRefusedHz > 0)
      toast("Rig filter is " + std::to_string(rigState_.widthHz) + " Hz, not the " +
            std::to_string(rigState_.widthRefusedHz) + " Hz asked for");
    updateWaterfallDirection();
    updateWarnings();
    rx_.setAudioReverse(audioLowerSideband(false));   // Olivia and QPSK follow the rig's sideband
    if (!tx_.transmitting()) tx_.setAudioReverse(audioLowerSideband(true));
    // The rig changed sideband (or came, or went): the tones follow it.
    if (sidebandSwap() != sidebandSwapped_) {
      applyRttyParams(true);
      if (!audioMode()) toast(sidebandSwapped_ ? "Rig on the upper sideband: mark and space swapped" : "Mark and space as configured");
    }
    if (wasConnected != rigState_.connected) updateRigControls();
  } else if (auto* qr = std::get_if<QsyResultEvent>(&e)) {
    if (auto revertHz = qsyHold_.finished(qr->hz, qr->ok, QsyHold::Clock::now())) {
      rigState_.freqHz = *revertHz;
      updateFreqDisplay(rigState_);
      updateDupe();
    }
    if (!qr->ok) toast("Rig QSY failed: " + qr->error);
  } else if (auto* ptt = std::get_if<PttEvent>(&e)) {
    pttText_.clear();   // poll() rewrites the label
    gtk_widget_remove_css_class(pttLabel_, ptt->on ? "ptt-rx" : "ptt-tx");
    gtk_widget_add_css_class(pttLabel_, ptt->on ? "ptt-tx" : "ptt-rx");
    radioDecoder_.setMuted(ptt->on);   // the receiver is muted by tx_.onPtt, at the keying itself
  } else if (auto* echo = std::get_if<TxEchoEvent>(&e)) {
    txSentAny_ = true;
    appendEcho(echo->text);
  } else if (auto* m = std::get_if<MessageEvent>(&e)) {
    toast(m->text);
  } else if (auto* sp = std::get_if<ClusterSpotEvent>(&e)) {
    addSpot(sp->spot);
  } else if (auto* cs = std::get_if<ClusterStatusEvent>(&e)) {
    gtk_label_set_text(GTK_LABEL(bandMapStatus_), cs->info.c_str());
  } else if (auto* cl = std::get_if<ClusterLineEvent>(&e)) {
    gtk_label_set_text(GTK_LABEL(bandMapStatus_), cl->line.substr(0, 120).c_str());
  } else if (auto* cb = std::get_if<CallbookEvent>(&e)) {
    applyCallbook(cb->result);
  } else if (auto* sk = std::get_if<SkimmerTextEvent>(&e)) {
    onSkimmerText(*sk);
  } else if (auto* up = std::get_if<LogUploadEvent>(&e)) {
    onLogUpload(*up);
  } else if (std::get_if<LogUploadIdleEvent>(&e)) {
    onLogUploadIdle();
  }
}

bool MainWindow::lsbLike() const {
  if (!rigState_.connected) return !audioMode();   // PSK and Olivia are worked on the upper sideband
  const std::string& m = rigState_.mode;
  return m == "LSB" || m == "RTTY" || m == "PKTLSB" || m == "CWR";
}

// Issue #31: a skimmer channel is its distance from the tones in use, as AFC is. On a
// sideband that comes to dial -/+ the channel's audio mark; in the rig's RTTY modes (FSK)
// the dial is the mark of a signal on the tones, so a channel there must not count the
// whole audio tone again (it put stations about 2 kHz off).
double MainWindow::audioMarkRadioFrequency(double audioMarkHz) const {
  // CW with the rig in CW: the dial is the frequency of a station heard at the rig's pitch,
  // which the tone setting stands for. On a sideband the dial is that of the carrier, as below.
  if (cw() && rigState_.connected && (rigState_.mode == "CW" || rigState_.mode == "CWR")) {
    const double off = std::round(audioMarkHz - settings_.cwToneHz);
    return lsbLike() ? dialFreqHz() - off : dialFreqHz() + off;
  }
  const double tone = activeRtty().markFreq;
  return markRadioFrequency(dialFreqHz(), rigState_.connected ? rigState_.mode : "", lsbLike(), tone,
                            audioMarkHz - tone);
}

double MainWindow::radioFrequencyAudioMark(double markRfHz) const {
  return audioMarkForRadioFrequency(markRfHz, dialFreqHz(), rigState_.connected ? rigState_.mode : "", lsbLike(),
                                    activeRtty().markFreq);
}

bool MainWindow::sidebandSwap() const {
  return settings_.followRigSideband && rigState_.connected && isUpperSidebandMode(rigState_.mode);
}

RttyParams MainWindow::activeRtty() const {
  return sidebandSwap() ? settings_.rtty.swappedTones() : settings_.rtty;
}

bool MainWindow::fixedToneRtty() const {
  return !audioMode() && settings_.lockTones && rig_.isOpen();
}

void MainWindow::queueQsy(double hz) {
  if (!rig_.isOpen()) { toast("Rig not connected"); return; }
  qsyHold_.request(hz, rigState_.freqHz);
  rigState_.freqHz = hz;
  updateFreqDisplay(rigState_);
  {
    std::lock_guard<std::mutex> lk(qsyMu_);
    pendingQsyHz_ = hz;
  }
  qsyCv_.notify_one();
}

void MainWindow::queueRigMode(const std::string& mode) {
  if (!rig_.isOpen()) return;
  {
    std::lock_guard<std::mutex> lk(qsyMu_);
    pendingQsyMode_ = mode;
  }
  qsyCv_.notify_one();
}

void MainWindow::qsyLoop() {
  for (;;) {
    std::optional<double> hz;
    std::optional<std::string> mode;
    {
      std::unique_lock<std::mutex> lk(qsyMu_);
      qsyCv_.wait(lk, [this] { return qsyQuit_ || pendingQsyHz_.has_value() || pendingQsyMode_.has_value(); });
      if (qsyQuit_ && !pendingQsyHz_ && !pendingQsyMode_) return;
      hz = pendingQsyHz_;
      pendingQsyHz_.reset();
      if (!hz) {
        mode = pendingQsyMode_;
        pendingQsyMode_.reset();
      }
    }
    if (hz) {
      bool ok = rig_.setFreq(*hz);
      events_.push(QsyResultEvent{*hz, ok, ok ? "" : rig_.state().error});
    } else if (mode) {
      if (!rig_.setMode(*mode))
        events_.push(MessageEvent{"Rig mode: " + rig_.state().error, true});
    }
  }
}

void MainWindow::updateWaterfallDirection() {
  int d = settings_.waterfallDirection;
  wf_.setReversed(d == 2 || (d == 0 && lsbLike()));
}

void MainWindow::updateFreqDisplay(const RigState& s) {
  long hz = std::lround(s.connected ? s.freqHz : settings_.manualDialHz);
  wf_.setDialHz(static_cast<double>(hz));
  char buf[32];
  snprintf(buf, sizeof buf, "%ld.%03ld.%02ld", hz / 1000000, (hz / 1000) % 1000, (hz % 1000) / 10);
  gtk_label_set_text(GTK_LABEL(freqLabel_), buf);
  updateBandHighlight();
  if (!s.connected) {
    gtk_label_set_text(GTK_LABEL(modeLabel_), settings_.rig.enabled ? "rig offline" : "manual");
    return;
  }
  std::string mode = s.mode + (s.widthHz > 0 ? " " + std::to_string(s.widthHz) : "");
  gtk_label_set_text(GTK_LABEL(modeLabel_), mode.c_str());
  if (!s.error.empty()) gtk_label_set_text(GTK_LABEL(statusLabel_), ("rig: " + s.error).c_str());
  // Keep the Filter control in step with what the rig reports.
  int sel = 0;
  for (int i = 1; kFilterHz[i] > 0; ++i) if (kFilterHz[i] == s.widthHz) sel = i;
  if (static_cast<int>(gtk_drop_down_get_selected(GTK_DROP_DOWN(filterDrop_))) != sel) {
    suppressControlEvents_ = true;
    gtk_drop_down_set_selected(GTK_DROP_DOWN(filterDrop_), sel);
    suppressControlEvents_ = false;
  }
  // And the IF shift control with the rig's IF shift, so a click steps from where the rig
  // is (not from the control's range limit). Not while the operator is editing it.
  if (s.ifShiftKnown && gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ifShiftSpin_)) != s.ifShiftHz) {
    GtkRoot* root = gtk_widget_get_root(ifShiftSpin_);
    GtkWidget* focus = root ? gtk_root_get_focus(root) : nullptr;
    bool editing = focus && (focus == ifShiftSpin_ || gtk_widget_is_ancestor(focus, ifShiftSpin_));
    if (!editing) {
      suppressControlEvents_ = true;
      gtk_spin_button_set_value(GTK_SPIN_BUTTON(ifShiftSpin_), s.ifShiftHz);
      suppressControlEvents_ = false;
    }
  }
}

RxHighlightContext MainWindow::highlightContext() const {
  RxHighlightContext c;
  c.myCall = settings_.myCall;
  if (callEntry_) {
    const char* call = gtk_editable_get_text(GTK_EDITABLE(callEntry_));
    if (call) c.wantedCall = call;
  }
  if (scp_.loaded()) c.scp = &scp_;
  return c;
}

void MainWindow::appendRx(int slot, const std::string& text) {
  if (slot < 0 || slot >= static_cast<int>(rxBufs_.size())) return;
  GtkTextBuffer* buf = rxBufs_[slot];
  std::string& word = rxWord_[slot];
  const RxHighlightContext hl = highlightContext();
  for (char raw : text) {
    char c = rxBreaks_[slot].feed(raw);
    if (c == 0) continue;
    if (slot == rx_.primarySlot()) {
      if (c == '\n') { gtReportLine(rxLine_); rxLine_.clear(); }
      else { rxLine_.push_back(c); if (rxLine_.size() > 400) { gtReportLine(rxLine_); rxLine_.clear(); } }
      rxTextLog_.push_back(c);
      if (rxTextLog_.size() > (8u << 20)) rxTextLog_.erase(0, 4u << 20);
      sessionWrite(std::string(1, c), false);
      pskReportRx(c);
    }
    // Received text after sent text starts a line of its own, also when it arrives before
    // onTxEnded() has noticed the transmission is over (the receiver unmutes at unkeying).
    if (echoStarted_[slot]) {
      echoStarted_[slot] = false;
      if (!rxLineStart_[slot] && c != '\n') {
        appendKeepingSelection(buf, "\n", 1);
        rxLineStart_[slot] = true;
      }
    }
    // A selection that reaches the end of the text must not grow with what arrives.
    if (rxLineStart_[slot] && c != '\n' && settings_.rxTimestamps) {
      std::string stamp = "[" + Logbook::nowUtc().substr(11, 8) + "] ";
      appendKeepingSelection(buf, stamp.c_str(), -1, timeTags_[slot]);
    }
    rxLineStart_[slot] = (c == '\n');
    char s[2] = {c, 0};
    appendKeepingSelection(buf, s, 1);
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '/') {
      word.push_back(c);
    } else {
      if (!word.empty()) {
        GtkTextIter wordStart;
        gtk_text_buffer_get_end_iter(buf, &wordStart);
        gtk_text_iter_backward_chars(&wordStart, static_cast<int>(word.size()) + 1);  // + the delimiter
        for (const RxSpan& span : rxHighlight_[slot].word(word, hl)) {
          GtkTextTag* tag = nullptr;
          switch (span.mark) {
            case RxMark::Call: tag = callTags_[slot]; break;
            case RxMark::KnownCall: tag = scpTags_[slot]; break;
            case RxMark::MyCall: tag = myCallTags_[slot]; break;
            case RxMark::Cq: tag = cqTags_[slot]; break;
            case RxMark::Report: tag = reportTags_[slot]; break;
            case RxMark::Exchange: tag = exchangeTags_[slot]; break;
          }
          GtkTextIter a = wordStart, b;
          gtk_text_iter_forward_chars(&a, static_cast<int>(span.pos));
          b = a;
          gtk_text_iter_forward_chars(&b, static_cast<int>(span.len));
          gtk_text_buffer_apply_tag(buf, tag, &a, &b);
        }
      }
      if (c == '\n') rxHighlight_[slot].newLine();
      word.clear();
    }
  }
  // Trim very long buffers.
  if (gtk_text_buffer_get_char_count(buf) > 200000) {
    GtkTextIter a, b;
    gtk_text_buffer_get_start_iter(buf, &a);
    gtk_text_buffer_get_iter_at_offset(buf, &b, 50000);
    gtk_text_buffer_delete(buf, &a, &b);
  }
  gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(rxViews_[slot]), rxEndMarks_[slot]);
}

void MainWindow::appendEcho(const std::string& text) {
  std::string t;
  for (char c : text) if (c != '\r') t.push_back(c);
  sessionWrite(t, true);
  if (t.empty()) return;
  // Every pane shows what was sent, so the exchange reads in order whichever one is watched.
  // Sent lines are stamped like received ones (issue #48), as the session file does.
  const std::string stamp = settings_.rxTimestamps ? "[" + Logbook::nowUtc().substr(11, 8) + "] " : "";
  for (size_t i = 0; i < rxBufs_.size(); ++i) {
    rxWord_[i].clear();   // a received word does not continue through what was sent
    rxHighlight_[i].newLine();
    // With timestamps, a transmission starts a stamped line of its own even when what is
    // sent has no line break first (the rig's CAT keyer sends none).
    if (!stamp.empty() && !echoStarted_[i] && !rxLineStart_[i]) {
      appendKeepingSelection(rxBufs_[i], "\n", 1);
      rxLineStart_[i] = true;
    }
    echoStarted_[i] = true;
    size_t from = 0;
    while (from < t.size()) {
      size_t nl = t.find('\n', from);
      size_t to = nl == std::string::npos ? t.size() : nl + 1;
      if (rxLineStart_[i] && t[from] != '\n' && !stamp.empty()) appendKeepingSelection(rxBufs_[i], stamp.c_str(), -1, timeTags_[i]);
      appendKeepingSelection(rxBufs_[i], t.c_str() + from, static_cast<int>(to - from), echoTags_[i]);
      rxLineStart_[i] = t[to - 1] == '\n';
      from = to;
    }
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(rxViews_[i]), rxEndMarks_[i]);
  }
}

void MainWindow::clearRx() {
  for (size_t i = 0; i < rxBufs_.size(); ++i) {
    gtk_text_buffer_set_text(rxBufs_[i], "", -1);
    rxWord_[i].clear();
    rxLineStart_[i] = true;
    rxBreaks_[i].reset();
    rxHighlight_[i].newLine();
  }
}

// Clear every text area. While transmitting, only the not-yet-sent TX text is
// dropped so the on-air record of what actually went out stays visible.
void MainWindow::clearText() {
  clearRx();
  if (tx_.transmitting()) clearUnsentTx();
  else clearTxBuffer();
}

void MainWindow::showAudioProblem(const std::string& msg) {
  if (!audioBanner_) return;
  adw_banner_set_title(ADW_BANNER(audioBanner_), msg.c_str());
  adw_banner_set_revealed(ADW_BANNER(audioBanner_), !msg.empty());
}

void MainWindow::checkInputHealth() {
  // An input that stopped by itself is started again, up to three times and a second apart;
  // after that the banner below reports it (issue #91).
  const int64_t now = g_get_monotonic_time();
  if (engine_.inputStopped() && inputRestarts_ < 3 && now - inputRestartedAt_ > G_USEC_PER_SEC) {
    ++inputRestarts_;
    inputRestartedAt_ = now;
    std::string err;
    if (engine_.restartInput(err)) {
      inputOpenedAt_ = now;   // watch it again from here
      inputWarned_ = false;
    } else {
      inputOpenedAt_ = 0;
      showAudioProblem("Audio input " + inputLabel_ + " stopped and could not be started again: " + err +
                       ". Nothing is being decoded.");
    }
    return;
  }
  if (inputOpenedAt_ == 0) return;
  if (!engine_.inputOpen()) { inputOpenedAt_ = 0; return; }
  const double seconds = static_cast<double>(g_get_monotonic_time() - inputOpenedAt_) / G_USEC_PER_SEC;
  const InputHealth h = inputHealth(engine_.inputFrames(), engine_.inputHeard(), engine_.inputRate(), seconds);
  if (h == InputHealth::Waiting) return;
  if (h == InputHealth::Ok) {
    if (inputWarned_) showAudioProblem("");
    inputWarned_ = false;
    inputOpenedAt_ = 0;   // it works: stop watching
    return;
  }
  if (inputWarned_) return;
  inputWarned_ = true;
  if (h == InputHealth::NoData) {
    showAudioProblem("Audio input " + inputLabel_ + " opened, but no audio is arriving from it. For an aggregate "
                     "device, check in Audio MIDI Setup that its input sub-device is ticked and runs at the "
                     "aggregate's sample rate, then reopen Preferences → Audio.");
  } else {
    showAudioProblem("Audio input " + inputLabel_ + " is sending only silence (every sample is zero). On macOS, "
                     "allow GTTY under System Settings → Privacy & Security → Microphone and restart it. "
                     "Also check that the Input channel in Preferences → Audio is the one the radio's audio is on.");
  }
}

void MainWindow::toast(const std::string& msg) {
  if (!toasts_) return;
  AdwToast* t = adw_toast_new(msg.c_str());
  adw_toast_set_timeout(t, 4);
  adw_toast_overlay_add_toast(toasts_, t);
}

void MainWindow::onAction(GSimpleAction* a, GVariant*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  std::string name = g_action_get_name(G_ACTION(a));
  if (name == "close") {
    gtk_window_close(GTK_WINDOW(self->window_));   // through onCloseRequest, as the title-bar X
  } else if (name == "prefs") {
    // Reopening the sound cards first lets Preferences list devices added since gtty started
    // (see openAudio); not while transmitting, which that would cut off.
    if (!self->tx_.transmitting()) self->openAudio();
    showPrefsDialog(self->window_, self->settings_, [self] {
      self->settings_.save();
      self->applySettings();
    });
  } else if (name == "profile-clone") self->cloneProfile();
  else if (name == "profile-rename") self->renameProfile();
  else if (name == "profile-delete") self->deleteProfile();
  else if (name == "profile-reset") self->resetProfile();
  else if (name == "cw-id") self->sendCwId();
  else if (name == "other-shift") self->applyOtherShift();
  else if (name == "zero-beat") self->zeroBeat();
  else if (name == "reset-afc") { self->rx_.resetAfc(); self->primaryAfc_ = 0; }
  else if (name == "clear-rx") self->clearRx();
  else if (name == "clear-text") self->clearText();
  else if (name == "clear-notches") self->clearNotches();
  else if (name == "logbook") self->openLogDialog();
  else if (name == "export-adif") self->exportAdif();
  else if (name == "export-cabrillo") self->exportCabrillo();
  else if (name == "upload-log") self->uploadPending();
  else if (name == "log-qso") self->logQso();
  else if (name == "clear-qso") self->clearQsoFields();
  else if (name == "abort-tx") self->abortTx();
  else if (name == "start-tx") self->startTx();
  else if (name == "stop-tx") self->stopTx();
  else if (name == "help") {
    // The user manual: the GitHub wiki, generated from docs/.
    GtkUriLauncher* l = gtk_uri_launcher_new(kManualUrl);
    gtk_uri_launcher_launch(l, GTK_WINDOW(self->window_), nullptr, nullptr, nullptr);
    g_object_unref(l);
  } else if (name == "about") {
    // The names are those of the AUTHORS file (gtty_authors.h is written from it).
    AdwDialog* about = adw_about_dialog_new();
    g_object_set(about, "application-name", "gtty", "version", gtty::version(),
                 "developer-name", "gtty contributors",
                 "comments", "Amateur radio RTTY terminal: AFSK/FSK modem, Hamlib rig control, parallel decoders.",
                 "website", kManualUrl,
                 "license-type", GTK_LICENSE_GPL_3_0,
                 "developers", kGttyDevelopers, nullptr);
    if (kGttyThanks[0]) adw_about_dialog_add_credit_section(ADW_ABOUT_DIALOG(about), "Thanks to", kGttyThanks);
    adw_dialog_present(about, self->window_);
  }
}

// ------------------------------------------------- configuration profiles

void MainWindow::applySettings() {
  ctx_.myCall = settings_.myCall; ctx_.myName = settings_.myName;
  ctx_.myQth = settings_.myQth; ctx_.myGrid = settings_.myGrid;
  std::string err;
  if (settings_.logDbPath != openLogPath_) {
    log_.close();
    openLogPath_.clear();
    uploadsOut_.clear();   // answers still to come are about the other logbook's QSOs
    if (log_.open(settings_.logDbPath, err)) openLogPath_ = settings_.logDbPath;
    else toast("Logbook: " + err);
  }
  loadCountryFile();
  // The contest decides what a dupe is and which QSOs the count names.
  log_.setContest(settings_.contestId, settings_.contestSince);
  updateQsoCount();
  refreshLogDialog(logWindow_, openLogPath_);
  updateDupe();
  bandMapDirty_ = true;
  if (!settings_.scpPath.empty()) scp_.load(settings_.scpPath, err);
  openRadioDecoder();   // before the keyer and the PTT port: see RigDecodePort
  openAudio();
  openRig();
  openGridTracker();
  openN1mm();
  openRpc();
  openSpotServer();
  openPskReporter();
  openSessionLog();
  openCluster();
  placeSidebar();
  setBandMapVisible(settings_.bandMapVisible);
  setModemOnly(settings_.modemOnly);
  applyDecoderSettings();
  lookedUpCall_.clear();
  updateFreqDisplay(rigState_);
  applyRttyParams(true);
  syncControlsFromSettings();
  updateBandHighlight();
  applyTheme();
  applyCss();
}

void MainWindow::rebuildProfilesMenu() {
  g_menu_remove_all(profilesMenu_);
  GMenu* list = g_menu_new();
  for (const auto& name : Profiles::list()) {
    GMenuItem* it = g_menu_item_new(name.c_str(), nullptr);
    g_menu_item_set_action_and_target_value(it, "win.profile", g_variant_new_string(name.c_str()));
    g_menu_append_item(list, it);
    g_object_unref(it);
  }
  g_menu_append_section(profilesMenu_, nullptr, G_MENU_MODEL(list));
  g_object_unref(list);
  GMenu* ops = g_menu_new();
  g_menu_append(ops, "_Clone…", "win.profile-clone");
  g_menu_append(ops, "_Rename…", "win.profile-rename");
  g_menu_append(ops, "Reset to _defaults…", "win.profile-reset");
  g_menu_append(ops, "_Delete…", "win.profile-delete");
  g_menu_append_section(profilesMenu_, "Active configuration", G_MENU_MODEL(ops));
  g_object_unref(ops);
  if (profileAction_) g_simple_action_set_state(profileAction_, g_variant_new_string(settings_.profile.c_str()));
  bool isDefault = settings_.profile == Profiles::kDefault;
  for (const char* n : {"profile-rename", "profile-delete"}) {
    GAction* a = g_action_map_lookup_action(G_ACTION_MAP(window_), n);
    if (a) g_simple_action_set_enabled(G_SIMPLE_ACTION(a), !isDefault);
  }
}

void MainWindow::updateTitle() {
  std::string title = settings_.profile == Profiles::kDefault ? "gtty" : "gtty — " + settings_.profile;
  gtk_window_set_title(GTK_WINDOW(window_), title.c_str());
}

void MainWindow::onProfileSelected(GSimpleAction*, GVariant* name, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (name && g_variant_is_of_type(name, G_VARIANT_TYPE_STRING)) self->switchProfile(g_variant_get_string(name, nullptr));
}

void MainWindow::switchProfile(const std::string& name) {
  if (name == settings_.profile) return;
  if (!Profiles::exists(name)) { toast("No configuration named " + name); rebuildProfilesMenu(); return; }
  settings_.save();              // keep what we are leaving
  abortTx();
  if (autoCq_) setAutoCq(false);
  Settings s;
  s.loadProfile(name);
  settings_ = std::move(s);
  settings_.save();              // records the active profile (and creates Default's file if needed)
  applySettings();
  rebuildProfilesMenu();
  updateTitle();
  toast("Configuration: " + name);
}

void MainWindow::cloneProfile() {
  settings_.save();
  promptName("Clone configuration", "Copy the \"" + settings_.profile + "\" configuration under a new name and switch to it.",
             settings_.profile + " copy", [this](const std::string& to) {
    std::string err;
    if (!Profiles::clone(settings_.profile, to, err)) { toast(err); return; }
    switchProfile(to);
  });
}

void MainWindow::renameProfile() {
  if (settings_.profile == Profiles::kDefault) return;
  promptName("Rename configuration", "New name for \"" + settings_.profile + "\".", settings_.profile,
             [this](const std::string& to) {
    if (to == settings_.profile) return;
    settings_.save();
    std::string err;
    if (!Profiles::rename(settings_.profile, to, err)) { toast(err); return; }
    settings_.profile = to;
    settings_.save();
    rebuildProfilesMenu();
    updateTitle();
  });
}

void MainWindow::deleteProfile() {
  if (settings_.profile == Profiles::kDefault) return;
  std::string victim = settings_.profile;
  confirm("Delete configuration?", "\"" + victim + "\" will be removed and gtty will switch to the Default configuration.",
          "Delete", [this, victim] {
    switchProfile(Profiles::kDefault);
    std::string err;
    if (!Profiles::remove(victim, err)) toast(err);
    rebuildProfilesMenu();
  });
}

void MainWindow::resetProfile() {
  confirm("Reset configuration?", "All settings in \"" + settings_.profile + "\" return to their built-in defaults.",
          "Reset", [this] {
    abortTx();
    if (autoCq_) setAutoCq(false);
    Settings d;
    d.profile = settings_.profile;
    d.setDefaultPaths();
    settings_ = std::move(d);
    settings_.save();
    applySettings();
    toast("Configuration reset to defaults");
  });
}

void MainWindow::promptName(const std::string& title, const std::string& body, const std::string& initial,
                            std::function<void(const std::string&)> done) {
  AdwDialog* dlg = adw_alert_dialog_new(title.c_str(), body.c_str());
  GtkWidget* entry = gtk_entry_new();
  gtk_editable_set_text(GTK_EDITABLE(entry), initial.c_str());
  gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
  adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dlg), entry);
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dlg), "cancel", "_Cancel", "ok", "_OK", nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dlg), "ok", ADW_RESPONSE_SUGGESTED);
  adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dlg), "ok");
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dlg), "cancel");
  struct Ctx { MainWindow* self; GtkWidget* entry; std::function<void(const std::string&)> done; };
  auto* ctx = new Ctx{this, entry, std::move(done)};
  g_signal_connect_data(dlg, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer p) {
    auto* c = static_cast<Ctx*>(p);
    if (g_strcmp0(response, "ok") != 0) return;
    std::string name = gtk_editable_get_text(GTK_EDITABLE(c->entry));
    while (!name.empty() && name.back() == ' ') name.pop_back();
    while (!name.empty() && name.front() == ' ') name.erase(name.begin());
    if (!Profiles::validName(name)) { c->self->toast("Invalid configuration name"); return; }
    c->done(name);
  }), ctx, [](gpointer p, GClosure*) { delete static_cast<Ctx*>(p); }, static_cast<GConnectFlags>(0));
  adw_dialog_present(dlg, window_);
  gtk_widget_grab_focus(entry);
}

void MainWindow::confirm(const std::string& title, const std::string& body, const std::string& verb,
                         std::function<void()> done) {
  AdwDialog* dlg = adw_alert_dialog_new(title.c_str(), body.c_str());
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dlg), "cancel", "_Cancel", "ok", verb.c_str(), nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dlg), "ok", ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dlg), "cancel");
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dlg), "cancel");
  auto* fn = new std::function<void()>(std::move(done));
  g_signal_connect_data(dlg, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer p) {
    if (g_strcmp0(response, "ok") == 0) (*static_cast<std::function<void()>*>(p))();
  }), fn, [](gpointer p, GClosure*) { delete static_cast<std::function<void()>*>(p); }, static_cast<GConnectFlags>(0));
  adw_dialog_present(dlg, window_);
}

// ------------------------------------------------------------------ decoders

void MainWindow::applyDecoderSettings() {
  size_t engines = rx_.bank().size();
  for (size_t i = 0; i < engines && i < settings_.decoders.size(); ++i) {
    const auto& d = settings_.decoders[i];
    if (i < 2) {
      rx_.configureSlot(i, [&](DemodConfig& c) {
        if (d.mode == 3) { c.filterLengthBits = d.filterBits; c.matchedWindow = d.window; c.atcTauSec = d.atcTau; }
        else applyDecoderMode(c, static_cast<DecoderMode>(d.mode));
      });
      if (modeDrops_[i]) {
        suppressControlEvents_ = true;
        gtk_drop_down_set_selected(GTK_DROP_DOWN(modeDrops_[i]), std::clamp(d.mode, 0, 3));
        suppressControlEvents_ = false;
      }
    }
    rx_.setSlotEnabled(i, d.enabled, d.votes);
    if (rxPanes_[i]) gtk_widget_set_visible(rxPanes_[i], d.enabled && d.show);
  }
  if (GtkWidget* vote = rxPanes_[rx_.voteSlot()]) {
    gtk_widget_set_visible(vote, settings_.showVotePane);
    GtkWidget* box = gtk_widget_get_parent(vote);
    if (engineRow_ && box == gtk_widget_get_parent(engineRow_)) {
      if (settings_.votePaneAbove) gtk_box_reorder_child_after(GTK_BOX(box), engineRow_, vote);
      else gtk_box_reorder_child_after(GTK_BOX(box), vote, engineRow_);
    }
  }
  if (rxPanes_[radioSlot()]) gtk_widget_set_visible(rxPanes_[radioSlot()], settings_.radioDecoderEnabled);
  if (audioMode()) {   // one decoder, one pane; the radio's own decoder reads RTTY
    if (GtkWidget* vote = rxPanes_[rx_.voteSlot()]) gtk_widget_set_visible(vote, TRUE);
  }
  rx_.setSkimmer(settings_.skimmerEnabled, settings_.waterfallLoHz, settings_.waterfallHiHz, settings_.skimmerStepHz);
  if (skimmerAction_) g_simple_action_set_state(skimmerAction_, g_variant_new_boolean(settings_.skimmerEnabled));
  if (!settings_.skimmerEnabled || !settings_.skimmerWaterfallCalls) { wf_.clearCallLabels(); wfLabels_.clear(); }
  const bool oliviaNow = isOlivia(settings_.rxMode) || cw();   // the Skimmer reads RTTY and PSK
  if (oliviaNow) { wf_.clearCallLabels(); wfLabels_.clear(); }
  if (!settings_.skimmerEnabled || oliviaNow) { skim_.clear(); skimDirty_ = true; }
  gtk_label_set_text(GTK_LABEL(skimStatus_), cw() ? "the Skimmer reads RTTY and PSK, not CW" : oliviaNow ? "the Skimmer reads RTTY and PSK, not Olivia or Contestia"
                     : !settings_.skimmerEnabled ? "skimmer off (menu or Preferences → Decoders)"
                     : psk() ? "listening for PSK signals across the passband" : "listening across the passband");
}

void MainWindow::onModeNotify(GObject* drop, GParamSpec*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  int slot = GPOINTER_TO_INT(g_object_get_data(drop, "slot"));
  if (slot < 0 || slot >= static_cast<int>(self->settings_.decoders.size())) return;
  self->settings_.decoders[slot].mode = static_cast<int>(gtk_drop_down_get_selected(GTK_DROP_DOWN(drop)));
  self->applyDecoderSettings();
}

void MainWindow::toggleNotch(double hz) {
  for (auto it = notches_.begin(); it != notches_.end(); ++it) {
    if (std::fabs(*it - hz) < 30) { notches_.erase(it); rx_.setNotches(notches_); wf_.setNotches(notches_); return; }
  }
  if (notches_.size() >= 4) notches_.erase(notches_.begin());
  notches_.push_back(std::round(hz));
  rx_.setNotches(notches_);
  wf_.setNotches(notches_);
}

void MainWindow::clearNotches() {
  notches_.clear();
  rx_.setNotches(notches_);
  wf_.setNotches(notches_);
}

void MainWindow::openSessionLog() {
  if (sessionFile_.is_open()) sessionFile_.close();
  if (!settings_.rxLogToFile) return;
  g_mkdir_with_parents(settings_.rxLogDir.c_str(), 0755);
  sessionDate_ = Logbook::nowUtc().substr(0, 10);
  std::string path = settings_.rxLogDir + "/gtty-" + sessionDate_ + ".txt";
  sessionFile_.open(path, std::ios::app);
  if (!sessionFile_) { toast("Cannot write session file " + path); return; }
  sessionFile_ << "\n=== session start " << Logbook::nowUtc() << " UTC ===\n";
}

void MainWindow::sessionWrite(const std::string& text, bool tx) {
  if (!sessionFile_.is_open()) return;
  static bool lineStart = true;
  static bool lastTx = false;
  for (char c : text) {
    if (lineStart) {
      sessionFile_ << "[" << Logbook::nowUtc().substr(11, 8) << (tx ? " TX] " : " RX] ");
      lineStart = false;
    } else if (tx != lastTx) {
      sessionFile_ << (tx ? " <TX> " : " <RX> ");
    }
    lastTx = tx;
    sessionFile_ << c;
    if (c == '\n') lineStart = true;
  }
}

gboolean MainWindow::onCloseRequest(GtkWindow*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  self->scope_.closeDetached();
  if (self->logWindow_) gtk_window_destroy(GTK_WINDOW(self->logWindow_));   // its "destroy" clears logWindow_
  self->settings_.save();
  self->tx_.abortTx();
  // The window and its widgets are destroyed when this returns, but the main loop keeps
  // running until the application notices it has no window left. A tick in between would
  // hand received text to widgets that are gone (issue #73), so stop the timers now.
  self->closing_ = true;
  if (self->tickId_) { g_source_remove(self->tickId_); self->tickId_ = 0; }
  if (self->callLookupId_) { g_source_remove(self->callLookupId_); self->callLookupId_ = 0; }
  return FALSE;
}

}  // namespace gtty
