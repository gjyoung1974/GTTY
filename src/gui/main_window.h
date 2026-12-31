// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#pragma once
#include <adwaita.h>

#include <condition_variable>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "core/audio/audio_engine.h"
#include "core/events.h"
#include "core/line_breaks.h"
#include "core/log/callbook.h"
#include "core/log/callsign.h"
#include "core/log/logbook.h"
#include "core/log/rx_highlight.h"
#include "core/macros.h"
#include "core/net/cluster_client.h"
#include "core/net/contest_clicks.h"
#include "core/net/fllog_client.h"
#include "core/net/xlog_client.h"
#include "core/net/n1mm_udp.h"
#include "core/log/scoring.h"
#include "core/net/psk_reporter.h"
#include "core/net/spot_server.h"
#include "core/net/wsjtx_udp.h"
#include "core/net/fldigi_rpc.h"
#include "core/net/xmlrpc_server.h"

#include <fstream>
#include "core/receiver.h"
#include "core/rig/rig_control.h"
#include "core/rig/rig_decode_port.h"
#include "core/transmitter.h"
#include "secret_store.h"
#include "settings.h"
#include "waterfall.h"
#include "xyscope.h"

namespace gtty {

class MainWindow {
 public:
  explicit MainWindow(AdwApplication* app);
  ~MainWindow();
  void present() { gtk_window_present(GTK_WINDOW(window_)); }

 private:
  // construction
  void buildUi(AdwApplication* app);
  GtkWidget* buildHeader();
  GtkWidget* buildScopeColumn();
  GtkWidget* buildRxPanes();
  GtkWidget* buildTxPane();
  GtkWidget* buildMacroBar();
  GtkWidget* buildBandBar();
  GtkWidget* buildLogRow();
  GtkWidget* buildControlRow();
  GtkWidget* buildStatusBar();
  GtkWidget* buildBandMap();
  void installActions();
  void installShortcuts();
  void applyCss();
  void applyTheme();

  // runtime
  void openAudio();          // the sound cards, then the transmitter (keyer port) on top of them
  void openAudioStreams();   // the sound cards only
  void openRig();
  void openRadioDecoder();
  // The radio's built-in decoder has the text slot after the engines and the vote.
  int radioSlot() const { return rx_.voteSlot() + 1; }
  void applyRttyParams(bool resetAfc);   // the modem parameters of both modes, and the waterfall cursors
  // The mode in use is PSK; is PSK or Olivia, the modes sent as audio and tuned by one
  // frequency (settings_.pskCarrierHz: the PSK carrier, the middle of Olivia's band).
  // CW is one of them as far as tuning goes (its frequency is settings_.cwToneHz, the
  // pitch of the station read), and is sent as audio or by a keyer.
  bool psk() const { return isPsk(settings_.rxMode); }
  bool audioMode() const { return isAudioMode(settings_.rxMode); }
  bool cw() const { return isCw(settings_.rxMode); }
  bool cwViaRig() const { return cw() && settings_.tx.cwMethod == TxConfig::CwMethod::Rig; }
  bool cwKeyer() const { return cw() && settings_.tx.cwMethod != TxConfig::CwMethod::Audio; }   // the rig's, or a WinKeyer
  bool sendsAudio() const { return audioMode() && !cwKeyer(); }   // the text goes out from the sound device
  // The rig mode set for the transmission of the audio mode in use ("" = the rig is left as it is).
  const std::string& audioTxMode() const { return cw() ? settings_.tx.cwTxMode : settings_.tx.pskTxMode; }
  // The audio frequency the decoder of the audio mode in use is tuned to.
  double carrierHz() const { return settings_.carrierFor(settings_.rxMode); }
  const char* modeName() const { return modemModeName(settings_.rxMode); }
  // Half the width of the PSK or Olivia signal: where the waterfall cursors go either side of its middle.
  double signalHalfWidthHz() const { return modemWidthHz(settings_.rxMode) / 2.0; }
  // Audio frequency of the signal tuned in: the RTTY mark, or the PSK carrier or the middle
  // of the Olivia signal, as AFC has it.
  double tunedAudioHz() const;
  void setPskCarrier(double hz, bool resetAfc);
  void updateModeUi();                   // show the controls and panes of the mode in use
  // Change the mode (the Mode control, or a logger). False while transmitting.
  bool setModem(RxMode m);
  // The rig is in a mode PSK and Olivia cannot be sent in (its FSK RTTY, CW) and nothing changes that on TX.
  bool rigModeWrongForPsk() const;
  bool rigModeWrongForKeyer() const;
  bool rigModeWrongForAfsk() const;
  // The audio is on the lower sideband, where Olivia's tones and QPSK's quarter turns are
  // the other way round: as the rig receives, and as it will transmit.
  bool audioLowerSideband(bool tx) const;
  // What stays wrong until it is put right, shown in the header bar: a toast is gone in four seconds.
  void updateWarnings();
  void warnKeyingOnce();   // RTTY is keyed, these modes are audio: said once
  std::string warnText_;
  bool keyingWarned_ = false;
  bool afskModeWarned_ = false;
  bool keyerModeWarned_ = false;
  GtkWidget* warnBox_ = nullptr;
  GtkWidget* warnLabel_ = nullptr;
  GtkWidget* imdLabel_ = nullptr;    // PSK: intermodulation distortion of an idling signal
  GtkWidget* zoomDrop_ = nullptr;    // waterfall zoom
  void setWaterfallZoom(int factor);
  // The macro set of the mode in use: RTTY has its own, PSK and Olivia share one.
  std::vector<MacroDef>& activeMacros() { return settings_.macrosFor(settings_.rxMode); }
  const std::vector<MacroDef>& activeMacros() const { return settings_.macrosFor(settings_.rxMode); }
  static void onModemNotify(GObject*, GParamSpec*, gpointer self);
  void syncControlsFromSettings();
  void poll();
  void handle(const Event& e);
  void appendRx(int slot, const std::string& text);
  void appendEcho(const std::string& text);
  void clearRx();
  void clearText();              // RX panes + TX buffer
  void updateFreqDisplay(const RigState& s);
  double dialFreqHz() const { return rigState_.connected ? rigState_.freqHz : settings_.manualDialHz; }
  // Lower-sideband operation: audio frequency rises as RF falls. RTTY is LSB by
  // convention, so this is also the assumption without a rig.
  bool lsbLike() const;
  // The radio frequency of a signal whose mark is at `audioMarkHz` in the audio (a skimmer channel).
  double audioMarkRadioFrequency(double audioMarkHz) const;
  double radioFrequencyAudioMark(double markRfHz) const;   // the inverse, with the dial where it is now
  // The rig is on the upper sideband and gtty follows it: mark and space are exchanged.
  bool sidebandSwap() const;
  // The tones in use: the configured ones, exchanged while sidebandSwap().
  RttyParams activeRtty() const;
  // RTTY keyed with fixed rig tones (FSK, TinyFSK, CAT text) while a rig is open:
  // waterfall and Skimmer clicks QSY the rig instead of moving the audio tone window.
  bool fixedToneRtty() const;
  bool sidebandSwapped_ = false;   // what the decoders and the transmitter were last given
  void updateWaterfallDirection();
  void setDial(double hz);          // QSY the rig, or the manual dial when no rig
  void queueQsy(double hz);         // non-blocking rig_set_freq on qsyThread_
  void queueRigMode(const std::string& mode);  // non-blocking rig_set_mode on qsyThread_
  void qsyLoop();
  void updateBandHighlight();
  static void setTooltipIfChanged(GtkWidget* w, const char* text);
  static void onBandClicked(GtkButton* b, gpointer self);

  // TX
  void startTx();
  void stopTx();
  void abortTx();
  void sendPendingTxText(bool flushAll = false);
  void insertTxText(const std::string& text);
  void stopTxNow();                                  // logger's main.rx: stop after the current character
  void insertLoggerTxText(const std::string& text);  // honors fldigi's "^r"
  void runMacro(int idx);
  void editMacro(int idx);

  // logging
  void logQso();
  void clearQsoFields();
  void updateDupe();
  void pickWord(const std::string& word);
  void pickContestWord(GtkTextView* view, const GtkTextIter& start, const std::string& word, size_t offset);
  // The whitespace-delimited word under a point of a receive pane (widget coordinates).
  bool rxTokenAt(GtkTextView* view, double x, double y, GtkTextIter* start, GtkTextIter* end, std::string* text);
  void prepareOtherShift(GtkTextView* view, double x, double y);   // on right-click: offer the other shift's reading
  // With "Send RX clicks to Not1MM" on: type a clicked word, or press a key, in Not1MM's window (xdotool, X11).
  void sendTokenToNot1mm(const std::string& token, bool advanceField, bool spaceBefore = false) const;
  mutable std::string lastNot1mmToken_;
  mutable std::chrono::steady_clock::time_point lastNot1mmSent_{};
  void sendKeyToNot1mm(const std::string& keyName) const;
  void applyOtherShift();                                          // menu item: rewrite the word in the pane
  void openLogDialog();
  void switchLogbook(const std::string& path);
  void exportAdif();
  void exportCabrillo();
  static void onCabrilloSaved(GObject* src, GAsyncResult* res, gpointer p);
  // The exchange a QSO with this serial number is sent: the contest's, or the serial number.
  std::string sentExchange(int serial) const;
  void updateQsoCount();
  void loadCountryFile();
  // Where a callsign is and, in a scored contest, what working it now would add: for the info label.
  std::string countryNote(const std::string& call) const;
  void toast(const std::string& msg);
  void showAudioProblem(const std::string& msg);   // empty hides the banner
  void checkInputHealth();   // warns in the banner while the open input brings no audio
  void checkAudioDevices();  // reopens the saved devices after the system's device list changed

  // configuration profiles (WSJT-X style "Configurations")
  void applySettings();            // re-open devices and services after settings_ changed
  void rebuildProfilesMenu();
  void updateTitle();
  void switchProfile(const std::string& name);
  void cloneProfile();             // copy the active profile under a new name and switch to it
  void renameProfile();
  void deleteProfile();
  void resetProfile();             // active profile back to built-in defaults
  void promptName(const std::string& title, const std::string& body, const std::string& initial,
                  std::function<void(const std::string&)> done);
  void confirm(const std::string& title, const std::string& body, const std::string& verb,
               std::function<void()> done);

  // decoders: per-engine modes, best-guess pane, skimmer
  void applyDecoderSettings();
  void onSkimmerText(const SkimmerTextEvent& e);
  void labelSkimmed(const std::string& text, double markHz);
  void tuneToSkimmed(double markHz, const std::string& call);
  void rebuildSkimList();
  void ageSkim();
  static void onModeNotify(GObject* drop, GParamSpec*, gpointer self);
  static void onSkimActivated(GtkListBox*, GtkListBoxRow* row, gpointer self);
  static void onSkimmerToggled(GSimpleAction* a, GVariant* v, gpointer self);

  // station aids: DX cluster band map, callbook, rig filter, tune, CW ID
  void openCluster();
  void openCallbook();
  void syncCallbookSecret();        // the callbook password and the system keyring
  // One password or key of the settings and its place in the keyring (main_window_log.cpp).
  // What was fetched or stored, and for which configuration (profile) and account.
  struct SecretSlot { std::string id, stored, profile; secrets::Key key; };
  struct SecretSpec {
    std::string Settings::*value;
    bool Settings::*inKeyring;
    std::function<secrets::Key()> key;   // from the settings as they are now; user empty: nothing to keep
    std::string what;                    // "callbook password", for the messages
    std::string where;                   // "Callbook": the Preferences page it is entered on
    std::function<void()> fetched;       // the value came from the keyring: hand it to whoever uses it
    bool forgetOldAccount = false;       // the account was changed: take the old one's entry out of the keyring
  };
  void syncSecret(SecretSlot& slot, const SecretSpec& spec);

  // online logbooks: LoTW through TQSL, QRZ.com, Wavelog, World Radio League (main_window_upload.cpp)
  UploadConfig uploadConfig() const;
  int uploadMode(UploadService s) const;                // Settings: 0 off, 1 as logged, 2 on request
  std::string uploadNotReady(UploadService s) const;    // what is missing to upload there; empty: nothing
  void openUploads();                                   // the settings were loaded or changed
  void uploadLogged(const Qso& q);                      // a QSO was logged
  void uploadPending();                                 // Upload QSOs in the menu
  void onLogUpload(const LogUploadEvent& e);
  void onLogUploadIdle();
  void addSpot(const Spot& s);
  void rebuildBandMap();
  void ageSpots();
  void setBandMapVisible(bool on);
  void placeSidebar();
  void setModemOnly(bool on);
  void scheduleCallLookup();
  void lookupCall();
  void applyCallbook(const CallbookResult& r);
  void sendCwId();
  void startTune();
  void updateRigControls();
  static void onSpotActivated(GtkListBox*, GtkListBoxRow* row, gpointer self);
  static void onFilterNotify(GObject*, GParamSpec*, gpointer self);
  static void onIfShiftChanged(GtkSpinButton* s, gpointer self);
  static void onTuneToggled(GtkToggleButton* b, gpointer self);
  static gboolean onCallLookupTimeout(gpointer self);
  static void onBandMapToggled(GSimpleAction* a, GVariant* v, gpointer self);
  static void onModemOnlyToggled(GSimpleAction* a, GVariant* v, gpointer self);

  // operating features
  void clearTxBuffer();
  void clearUnsentTx();
  void onTxEnded();
  void setAutoCq(bool on);
  void toggleNotch(double hz);
  void clearNotches();
  void openSessionLog();
  void sessionWrite(const std::string& text, bool tx);
  std::string unsentTxText() const;
  // fldigi-compatible XML-RPC
  void openRpc();
  void deferRpcUntilFirstFrame();
  void allowRpc();
  xmlrpc::Value rpcHandler(const std::string& method, const std::vector<xmlrpc::Value>& params);  // server thread
  xmlrpc::Value rpcDispatch(const std::string& method, const std::vector<xmlrpc::Value>& params); // main thread
  class RpcHost;                              // the window as core/net/fldigi_rpc sees it

  // GridTracker2 / WSJT-X UDP
  void openGridTracker();
  void gtTick();
  void gtSendStatus();
  void gtReportLine(const std::string& line);
  void gtReportQso(const Qso& q);
  void fllogReportQso(const Qso& q);
  void xlogReportQso(const Qso& q);
  // N1MM Logger+ UDP broadcasts
  void openN1mm();
  void n1mmTick();
  void n1mmReportQso(const Qso& q, int serial);
  N1mmStation n1mmStation() const;
  void openSpotServer();
  void spotSkimmed(const std::string& text, double markHz);
  void openPskReporter();
  void pskReportRx(char c);
  void gtHandle(const wsjtx::Incoming& in);

  // callbacks
  static gboolean onTick(gpointer self);
  static void onTxToggled(GtkToggleButton* b, gpointer self);
  static void onTxBufferChanged(GtkTextBuffer*, gpointer self);
  static void onRxClicked(GtkGestureClick* g, int n, double x, double y, gpointer self);
  static void onRxRightClickEnter(GtkGestureClick* g, int n, double x, double y, gpointer self);   // Return in Not1MM
  static void onRxSecondaryPressed(GtkGestureClick* g, int n, double x, double y, gpointer self);
  static gboolean onRxQueryTooltip(GtkWidget* view, int x, int y, gboolean keyboard, GtkTooltip* tip, gpointer self);
  static void onMacroClicked(GtkButton* b, gpointer self);
  static void onMacroRightClick(GtkGestureClick* g, int n, double x, double y, gpointer self);
  static gboolean onShortcut(GtkWidget*, GVariant* args, gpointer self);
  static void onControlChanged(GtkWidget*, gpointer self);
  static void onCwWpmChanged(GtkSpinButton* s, gpointer self);
  static void onCwPitchChanged(GtkSpinButton* s, gpointer self);
  void syncCwControls();
  // CW: bring the strongest station near the cursor onto the pitch. With a rig the dial
  // moves and the pitch stays; without one the cursor goes to the station.
  void zeroBeat();
  static void onControlNotify(GObject*, GParamSpec*, gpointer self);
  static void onTonesNotify(GObject*, GParamSpec*, gpointer self);
  static void onCallChanged(GtkEditable*, gpointer self);
  static void onAction(GSimpleAction* a, GVariant*, gpointer self);
  static void onProfileSelected(GSimpleAction* a, GVariant* name, gpointer self);
  static void onAdifSaved(GObject* src, GAsyncResult* res, gpointer self);
  static gboolean onCloseRequest(GtkWindow*, gpointer self);

  // core
  Settings settings_;
  EventQueue events_;
  AudioEngine engine_;
  RigControl rig_;
  RigDecodePort radioDecoder_;
  Receiver rx_;
  Transmitter tx_;
  Logbook log_;
  ScpDatabase scp_;
  CountryFile cty_;
  std::string ctyLoadedPath_;                 // the file cty_ holds
  ContestScore score_;                        // of the contest set, as of the last QSO logged
  std::vector<int64_t> scoreIds_;             // the QSO ids score_.perQso goes with
  MacroContext ctx_;
  RigState rigState_;
  double primaryAfc_ = 0;
  WsjtxUdpClient gt_;
  std::string rxLine_;                       // current line of the primary decoder
  std::map<std::string, int64_t> gtLastReported_;
  int64_t gtLastHeartbeat_ = 0, gtLastStatus_ = 0;
  std::string gtLastStatusKey_;
  bool suppressControlEvents_ = false;
  std::string openLogPath_;                  // logbook file currently open in log_
  ClusterClient cluster_;
  Callbook callbook_;
  GCancellable* secretCancel_ = g_cancellable_new();   // cancelled when the window goes: no keyring answer after that
  SecretSlot callbookSecret_, qrzLogSecret_, wavelogSecret_, wrlSecret_;
  bool secretWarned_ = false;  // said once that no keyring answers
  std::vector<Spot> spots_;                  // band map, sorted by frequency
  bool bandMapDirty_ = false;
  int64_t bandMapRebuiltAt_ = 0, spotsAgedAt_ = 0;
  std::string bandMapBand_;
  std::string lookedUpCall_, callInfo_;      // worked-before / callbook line for the Call field
  guint callLookupId_ = 0;
  std::string lastCallbookError_;
  bool rigHasIfShift_ = false;
  std::string pttText_;
  // A station the Skimmer heard, kept on the radio frequency it was heard on (issue #46):
  // a QSY moves where it is in the audio, not where it is on the band.
  // runner: the station last heard calling CQ on this frequency, if any (issue #51).
  struct SkimEntry { double rfHz; std::string text, call, runner; int64_t lastSeen; float quality; };
  std::vector<SkimEntry> skim_;
  bool skimDirty_ = false;
  int64_t skimRebuiltAt_ = 0;
  struct WfLabel { double markHz; int kind; int64_t at; };
  std::map<std::string, WfLabel> wfLabels_;   // callsign -> its last label on the waterfall

  // widgets
  GtkWidget* window_ = nullptr;
  GtkWidget* logWindow_ = nullptr;
  AdwToastOverlay* toasts_ = nullptr;
  GtkWidget* audioBanner_ = nullptr;         // persistent "audio not working" notice above the content
  // The input being watched by checkInputHealth: when it opened (0 = not watching), its name
  // for the banner, and whether the banner is showing a warning about it.
  int64_t inputOpenedAt_ = 0;
  std::string inputLabel_;
  bool inputWarned_ = false;
  // Times checkInputHealth has restarted the input since it was opened, and when it last did.
  int inputRestarts_ = 0;
  int64_t inputRestartedAt_ = 0;
  // What checkAudioDevices has seen of AudioEngine::deviceChanges, and when it last moved
  // (0 = nothing to act on).
  uint64_t deviceChangesSeen_ = 0;
  int64_t devicesChangedAt_ = 0;
  // Reopenings by checkAudioDevices in the 30 s that began at reopenWindowAt_.
  int64_t reopenWindowAt_ = 0;
  int reopenCount_ = 0;
  GMenu* profilesMenu_ = nullptr;
  GSimpleAction* bandMapAction_ = nullptr;
  GSimpleAction* modemOnlyAction_ = nullptr;
  GtkWidget* bandBar_ = nullptr;
  GtkWidget* macroBar_ = nullptr;
  GtkWidget* logRow_ = nullptr;
  GSimpleAction* skimmerAction_ = nullptr;
  GtkWidget* sideStack_ = nullptr;
  GtkWidget* skimList_ = nullptr;
  GtkWidget* skimStatus_ = nullptr;
  std::vector<GtkWidget*> rxPanes_;          // per text slot (engines, the vote slot, the radio's decoder)
  GtkWidget* engineRow_ = nullptr;           // the engine panes side by side; the best-guess pane goes above or below it
  std::vector<GtkWidget*> modeDrops_;        // per bank slot; null where the engine has no modes
  GtkWidget* bandMapBox_ = nullptr;
  GtkWidget* sidePaned_ = nullptr;       // the main column and the sidebar, either way round
  GtkWidget* mainBox_ = nullptr;
  GtkWidget* sidebarButton_ = nullptr;   // header bar
  GtkWidget* sidebarCollapse_ = nullptr; // sidebar header
  GtkWidget* bandMapList_ = nullptr;
  GtkWidget* bandMapStatus_ = nullptr;
  GtkWidget* bandMapThisBandCheck_ = nullptr;
  GtkWidget* clusterEntry_ = nullptr;
  GtkWidget* callInfoLabel_ = nullptr;
  GtkWidget* tuneButton_ = nullptr;
  GtkWidget* rigCtlBox_ = nullptr;
  GtkWidget* ifShiftRow_ = nullptr;
  GtkWidget* filterDrop_ = nullptr;
  GtkWidget* ifShiftSpin_ = nullptr;
  GSimpleAction* profileAction_ = nullptr;   // stateful "win.profile": the active profile name
  GtkWidget* freqLabel_ = nullptr;
  GtkWidget* modeLabel_ = nullptr;
  GtkWidget* pttLabel_ = nullptr;
  Waterfall wf_;
  XyScope scope_;
  GtkWidget* afcLabel_ = nullptr;
  GtkWidget* qualityBar_ = nullptr;   // drawing area: quality fill with the squelch gate marked
  float quality_ = 0.f;
  bool squelched_ = false;
  static void drawQuality(GtkDrawingArea*, cairo_t*, int w, int h, gpointer self);
  void updateQualityTooltip();
  GtkWidget* levelBar_ = nullptr;
  GtkWidget* statusLabel_ = nullptr;
  std::vector<GtkWidget*> rxViews_;
  std::vector<GtkTextBuffer*> rxBufs_;
  // The word last right-clicked, when it has another reading in the other Baudot shift.
  GtkTextBuffer* shiftFixBuf_ = nullptr;
  GtkTextMark* shiftFixStart_ = nullptr;
  GtkTextMark* shiftFixEnd_ = nullptr;
  std::string shiftFixFrom_, shiftFixTo_;
  std::vector<GtkTextMark*> rxEndMarks_;
  std::vector<std::string> rxWord_;
  std::vector<GtkTextTag*> callTags_;
  std::vector<GtkTextTag*> scpTags_;
  std::vector<GtkTextTag*> myCallTags_, cqTags_, reportTags_, exchangeTags_;
  std::vector<RxHighlighter> rxHighlight_;   // per pane: report / exchange state along the line
  RxHighlightContext highlightContext() const;
  std::vector<GtkTextTag*> echoTags_;
  GtkWidget* txView_ = nullptr;
  GtkTextBuffer* txBuf_ = nullptr;
  GtkTextMark* txSentMark_ = nullptr;
  GtkTextTag* txSentTag_ = nullptr;
  GtkWidget* txButton_ = nullptr;
  GtkWidget* afcCheck_ = nullptr;
  GtkWidget* atcCheck_ = nullptr;
  GtkWidget* revCheck_ = nullptr;
  GtkWidget* netCheck_ = nullptr;
  GtkWidget* lockCheck_ = nullptr;
  GtkWidget* autoRxCheck_ = nullptr;
  std::mutex qsyMu_;
  std::condition_variable qsyCv_;
  std::optional<double> pendingQsyHz_;
  std::optional<std::string> pendingQsyMode_;
  bool qsyQuit_ = false;
  std::thread qsyThread_;
  QsyHold qsyHold_;
  GtkWidget* autoCqCheck_ = nullptr;
  bool prevTxOn_ = false;
  int64_t txEndedAt_ = 0;
  bool autoCq_ = false;
  std::vector<bool> rxLineStart_;
  std::vector<bool> echoStarted_;   // per pane: this transmission's text has begun (onTxEnded clears it)
  std::vector<LineBreaks> rxBreaks_;  // per pane: CR, LF, CR LF -> one line break
  std::vector<GtkTextTag*> timeTags_;
  std::ofstream sessionFile_;
  std::string sessionDate_;
  std::string rxTextLog_;        // all primary-decoder text, for XML-RPC text.get_rx
  ContestClicks contestClicks_;
  std::vector<double> notches_;
  xmlrpc::Server rpc_;
  std::string rpcOpenAt_;                     // "bind:port" rpc_ is serving, so openRpc() leaves it be when unchanged
  bool rpcAllowed_ = false;                   // the first frame is painted: XML-RPC may listen (issue #77)
  GdkFrameClock* rpcPaintClock_ = nullptr;    // waiting on its after-paint for that first frame
  gulong rpcPaintId_ = 0;
  guint rpcFallbackId_ = 0;                   // opens XML-RPC anyway should no frame be painted
  RecordForwarder fllog_;
  LogUploader uploader_;
  struct UploadTally { int sent = 0, had = 0, failed = 0; std::string problem; };
  UploadTally uploadTally_[std::size(kUploadServices)];                // per service, since the queue last ran empty
  // QSOs given to the uploader and not answered for, by service and id, in the logbook now
  // open. An answer for anything else is not noted: ids start at 1 in every logbook, and
  // one that came after the logbook was changed would mark another QSO as uploaded.
  std::set<std::pair<int, int64_t>> uploadsOut_;
  bool uploadBusy_ = false;                   // a run asked for from the menu is still going
  unsigned uploadWarned_ = 0;                 // services said once to be not set up (bit per service)
  RecordForwarder xlog_{xlogSend};
  N1mmUdpSender n1mm_;
  std::string n1mmOpenAt_;                    // "host:port" n1mm_ sends to
  std::string n1mmLastRadio_, n1mmLastApp_;   // the last RadioInfo and AppInfo sent
  int64_t n1mmLastRadioAt_ = 0;
  SpotServer spotServer_;
  PskReporter pskr_;
  std::string pskrRxText_;                    // recent text of the primary decoder, for PSK Reporter
  struct SentSpot { double freqHz; int64_t at; };
  std::map<std::string, SentSpot> sentSpots_;   // callsign -> where and when it was last spotted
  std::unique_ptr<FldigiHost> rpcHost_;
  std::unique_ptr<FldigiRpc> fldigi_;
  int64_t txEmptySince_ = 0;   // monotonic µs when the TX buffer last became empty (0 = not empty)
  bool txSentAny_ = false;     // something was sent in this transmission (arms Auto RX)
  bool rxWhenTxEmpty_ = false; // a logger sent "^r": return to receive once the TX text has gone out
  GtkWidget* squelchScale_ = nullptr;
  GtkWidget* cwRow_ = nullptr;        // CW's own controls under the squelch: shown in CW
  GtkWidget* cwWpmSpin_ = nullptr;
  GtkWidget* cwPitchSpin_ = nullptr;
  GtkWidget* modemDrop_ = nullptr;       // RTTY, PSK31, PSK63, Olivia ...
  GtkWidget* rttyControls_ = nullptr;    // Baud, Shift and Tones: hidden in PSK and Olivia
  GtkWidget* voteTitle_ = nullptr;       // header of the primary receive pane
  GtkWidget* baudDrop_ = nullptr;
  GtkWidget* shiftDrop_ = nullptr;
  GtkWidget* tonesDrop_ = nullptr;
  GtkWidget* callEntry_ = nullptr;
  GtkWidget* rstSEntry_ = nullptr;
  GtkWidget* rstREntry_ = nullptr;
  GtkWidget* exchEntry_ = nullptr;
  GtkWidget* nameEntry_ = nullptr;
  GtkWidget* serialSpin_ = nullptr;
  GtkWidget* dupeLabel_ = nullptr;
  GtkWidget* qsoCountLabel_ = nullptr;
  std::vector<GtkWidget*> macroButtons_;
  std::vector<GtkWidget*> bandButtons_;
  guint tickId_ = 0;
  // Set once the window is closing: its widgets are about to be destroyed, so nothing
  // queued on the main loop may touch them any more.
  bool closing_ = false;
};

}  // namespace gtty
