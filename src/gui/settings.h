// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Persistent application settings.
//
// Settings live in named configuration profiles, like WSJT-X "Configurations":
// each profile is a complete GKeyFile at ~/.config/gtty/profiles/<name>.conf
// and ~/.config/gtty/gtty.conf records which profile is active. A legacy
// single-file gtty.conf is migrated into the "Default" profile on first load.
#pragma once
#include <algorithm>
#include <string>
#include <vector>

#include "core/macros.h"
#include "core/modem/rtty_demodulator.h"
#include "core/receiver.h"
#include "core/rig/rig_control.h"
#include "core/rtty_params.h"
#include "core/transmitter.h"

namespace gtty {

struct TonePreset {
  const char* name;
  double mark, space;   // 0/0 = custom
};
const std::vector<TonePreset>& tonePresets();
// Index of the preset matching these tones, or 0 (Custom).
int tonePresetIndex(double mark, double space);

struct BandPreset {
  std::string label;  // "20m"
  double hz;          // typical RTTY dial frequency
  double lastHz = 0;  // where the dial last was on this band (0 = not visited yet)
  double pskHz = 0;      // typical PSK dial frequency (upper sideband)
  double pskLastHz = 0;  // where the dial last was on this band in PSK
  double oliviaHz = 0;      // Olivia and Contestia calling frequency (dial, upper sideband, the signal 1500 Hz above)
  double oliviaLastHz = 0;  // where the dial last was on this band in Olivia or Contestia
  double cwHz = 0;          // where CW is heard: a dial frequency in the band's CW segment
  double cwLastHz = 0;      // where the dial last was on this band in CW
  // The preset and the memory of a mode: RTTY, PSK, Olivia and CW are not in the same place.
  double presetFor(RxMode m) const {
    const double hz = isCw(m) ? cwHz : isOlivia(m) ? oliviaHz : isAudioMode(m) ? pskHz : 0;
    return hz > 0 ? hz : this->hz;
  }
  double& lastFor(RxMode m) { return isCw(m) ? cwLastHz : isOlivia(m) ? oliviaLastHz : isAudioMode(m) ? pskLastHz : lastHz; }
  double lastFor(RxMode m) const { return isCw(m) ? cwLastHz : isOlivia(m) ? oliviaLastHz : isAudioMode(m) ? pskLastHz : lastHz; }
  // Where the dial goes when the mode becomes CW with the dial at `dialHz` on this band:
  // where it last was in CW (`cwLast`, 0 = not yet), else the CW preset. 0 = it stays, being
  // below the band's RTTY, PSK and Olivia frequencies already, which is where CW is.
  double dialForCw(double dialHz, double cwLast) const {
    double digital = hz;
    if (pskHz > 0) digital = std::min(digital, pskHz);
    if (oliviaHz > 0) digital = std::min(digital, oliviaHz);
    if (cwHz <= 0 || dialHz < digital) return 0;
    return cwLast > 0 && cwLast < digital ? cwLast : cwHz;
  }
};
std::vector<BandPreset> defaultBands();

// Named configuration profiles. "Default" always exists and cannot be renamed
// or deleted. Names are file names: no slashes, not starting with a dot.
struct Profiles {
  static constexpr const char* kDefault = "Default";
  static std::string dir();                              // ~/.config/gtty/profiles (created)
  static std::string path(const std::string& name);      // file for a profile
  static bool validName(const std::string& name);
  static bool exists(const std::string& name);           // Default is always reported as existing
  static std::vector<std::string> list();                // Default first, then case-insensitively sorted
  static std::string current();                          // active profile recorded in gtty.conf
  static void setCurrent(const std::string& name);
  // File operations. All return false and fill err on failure.
  static bool clone(const std::string& from, const std::string& to, std::string& err);
  static bool rename(const std::string& from, const std::string& to, std::string& err);  // updates current()
  static bool remove(const std::string& name, std::string& err);                         // current() falls back to Default
  // Move a pre-profile gtty.conf into profiles/Default.conf. Safe to call repeatedly.
  static void migrateLegacy();
};

// Per-engine decoder settings, indexed like the DecoderBank slots
// (0 A, 1 B: matched filters; 2 Correlator; 3 ML; 4 codec2).
struct DecoderSlotSettings {
  int mode = 0;              // DecoderMode: 0 Normal, 1 Selective, 2 Flutter, 3 Custom (matched filters only)
  double filterBits = 0.6;   // Custom: matched filter length in bit periods
  int window = 1;            // Custom: 0 boxcar, 1 Hann
  double atcTau = 1.0;       // Custom: ATC time constant (s)
  bool enabled = true;       // engine runs
  bool show = true;          // engine has an RX pane
  bool votes = true;         // engine takes part in the merged best guess
};
std::vector<DecoderSlotSettings> defaultDecoderSettings();

struct Settings {
  std::string profile = Profiles::kDefault;  // profile these settings were loaded from and save to

  // audio
  std::string inputDevice;    // PortAudio device name ("" = default)
  std::string outputDevice;
  int inputChannel = -1;      // -1 mix of left and right, else the channel, 0-based (0 left, 1 right, 2.. further)
  int outputChannel = 0;      // the channel AFSK and the monitor play on, 0-based (0 left, 1 right, 2.. further)
  // rig
  RigConfig rig;
  double manualDialHz = 14080000;  // used for band/GridTracker/logging when no rig is connected
  int rigFilterHz = 0;             // receiver filter width to select when the rig connects (0 = leave)
  std::vector<BandPreset> bands = defaultBands();
  // The mode in use
  RxMode rxMode = RxMode::Rtty;
  double pskCarrierHz = 1500;      // audio frequency the PSK or Olivia decoder is tuned to: the carrier, or the middle of the tones
  double pskAfcRangeHz = 20;       // PSK: how far AFC follows a signal from where it was tuned
  double oliviaSearchHz = 0;       // Olivia: how far either side of the cursor a signal is looked for (0 = a quarter of its bandwidth)
  int oliviaHoldBlocks = 2;        // Olivia: blocks the text is held back by until the signal is confirmed (0..2)
  double cwToneHz = 700;           // CW: audio frequency (pitch) of the station to read, and of the tone sent as audio; with the rig in CW, its pitch setting
  // The audio frequency the mode's decoder is tuned to: CW keeps its own, a pitch is not a PSK carrier.
  double& carrierFor(RxMode m) { return isCw(m) ? cwToneHz : pskCarrierHz; }
  double carrierFor(RxMode m) const { return isCw(m) ? cwToneHz : pskCarrierHz; }
  // rtty / demod
  RttyParams rtty;
  bool afc = true;
  bool atc = true;
  bool spectralAfc = false;
  bool adaptiveNotch = false;
  double afcRangeHz = 60;
  float squelch = 0.0f;
  bool netTx = true;          // TX follows AFC-tracked RX tones
  bool lockTones = false;     // keep RTTY tones fixed (waterfall/Skimmer QSY the rig instead)
  bool followRigSideband = true;   // swap mark and space while the rig is on the upper sideband
  std::vector<DecoderSlotSettings> decoders = defaultDecoderSettings();
  bool showVotePane = true;   // merged best-guess pane
  bool votePaneAbove = false;  // best-guess pane above the engine panes instead of under them
  bool skimmerEnabled = false;
  double skimmerStepHz = 50;  // channel spacing across the waterfall range
  bool skimmerWaterfallCalls = true;  // label identified stations on the waterfall
  bool skimmerCqOnly = false;         // Skimmer list: only stations calling CQ
  // The radio's built-in decoder, read from the serial port it prints on (Icom "RTTY Decode")
  bool radioDecoderEnabled = false;
  std::string radioDecoderDevice;
  int radioDecoderBaud = 9600;
  // tx
  TxConfig tx;
  bool autoRx = false;          // return to receive when the TX buffer has been empty for autoRxDelaySec
  double autoRxDelaySec = 2.0;
  bool clearTxOnRx = true;      // clear the TX pane when returning to receive
  bool txWordMode = false;      // type-ahead sends only completed words
  int autoCqIntervalSec = 5;    // pause between Auto CQ repeats
  int autoCqMacro = 1;          // 1-based macro button used by Auto CQ
  // rx display / logging
  bool rxTimestamps = false;
  bool rxLogToFile = false;
  std::string rxLogDir;
  // fldigi-compatible XML-RPC (CQRLOG, TLF, ...)
  bool rpcEnabled = false;
  std::string rpcBind = "127.0.0.1";
  int rpcPort = 7362;
  // station
  std::string myCall, myName, myQth, myGrid;
  // macros
  std::vector<MacroDef> macros = defaultMacros();           // RTTY
  std::vector<MacroDef> textMacros = defaultTextMacros();   // PSK, Olivia and Contestia
  // The set of the mode in use.
  std::vector<MacroDef> cwMacros = defaultCwMacros();       // CW
  std::vector<MacroDef>& macrosFor(RxMode m) { return isCw(m) ? cwMacros : isAudioMode(m) ? textMacros : macros; }
  const std::vector<MacroDef>& macrosFor(RxMode m) const { return isCw(m) ? cwMacros : isAudioMode(m) ? textMacros : macros; }
  // logging
  std::string scpPath;
  std::string logDbPath;
  std::string ctyPath;              // the country file (cty.dat from country-files.com)
  // The contest being worked (core/log/contest.h). Each QSO logged carries its name, the
  // dupe check keeps to it, and Export Cabrillo writes its log.
  std::string contestId;            // the Cabrillo CONTEST name ("CQ-WPX-RTTY"); blank: no contest
  std::string contestSince;         // UTC date its QSOs count from ("2026-02-14"); blank: all of that name
  std::string contestExchange;      // the exchange sent, '#' for the serial number ("#", "05 CA"); blank: the serial number
  // The header of the Cabrillo log
  std::string cabLocation;          // ARRL or RAC section, state or province; DX
  std::string cabOperator = "SINGLE-OP";
  bool cabAssisted = false;
  std::string cabBand = "ALL";
  std::string cabPower = "LOW";
  std::string cabTransmitter = "ONE";
  std::string cabOverlay, cabStation, cabClub, cabOperators, cabName, cabEmail;
  std::string cabAddress;           // lines separated by ';'
  std::string cabSoapbox;
  // N1MM Logger+ UDP broadcasts (core/net/n1mm_udp.h): what listens for N1MM hears gtty
  bool n1mmEnabled = false;
  std::string n1mmHost = "127.0.0.1";
  int n1mmPort = 12060;
  bool n1mmSendContacts = true;     // each logged QSO as a contactinfo packet
  bool n1mmSendRadio = true;        // frequency, mode and transmit state as RadioInfo packets
  bool not1mmXdotool = false;      // send clicked RX calls/exchanges to Not1MM via xdotool
  // GridTracker2 / WSJT-X UDP protocol
  bool gtEnabled = false;
  std::string gtHost = "127.0.0.1";
  int gtPort = 2237;
  bool gtSendDecodes = true;    // report decoded callsigns as Decode messages
  bool gtSendLogged = true;     // report logged QSOs
  bool gtAcceptReply = true;    // GridTracker click -> fill the Call field
  // Logged QSOs pushed to a logbook the way fldigi pushes them to fllog (fllog, QLog)
  bool fllogEnabled = false;
  std::string fllogHost = "127.0.0.1";
  int fllogPort = 8421;
  // Logged QSOs pushed to Xlog as fldigi pushes them (Xlog "remote data", TCP 7311)
  bool xlogEnabled = false;
  std::string xlogHost = "127.0.0.1";
  int xlogPort = 7311;
  // Online logbooks (core/log/log_upload.h). The modes: 0 off, 1 each QSO as it is logged,
  // 2 only on request (Upload QSOs in the menu).
  int lotwUpload = 0;
  std::string tqslPath = "tqsl";    // the TQSL program: a name on the PATH, or a path
  std::string lotwLocation;         // TQSL's Station Location; blank: the one TQSL finds for the callsign
  int qrzLogUpload = 0;
  std::string qrzLogKey;            // the logbook's API key (not the callbook password)
  bool qrzLogKeyInKeyring = false;  // as callbookPassInKeyring below
  std::string qrzLogUrl;            // blank: https://logbook.qrz.com/api. In the file only (tests point it at a stand-in)
  int wavelogUpload = 0;
  std::string wavelogUrl;           // the site: https://log.example.org
  std::string wavelogKey;           // a wl2_ token (API v2) or a read/write key of the older API
  bool wavelogKeyInKeyring = false;
  int wavelogStationId = 1;         // the station location's number in Wavelog
  int wrlUpload = 0;                // World Radio League
  std::string wrlKey;               // wrl_live_...: one key for the account
  bool wrlKeyInKeyring = false;
  std::string wrlLogbook;           // a logbook's name or id; blank: the account's default logbook
  std::string wrlUrl;               // blank: https://api.worldradioleague.com. In the file only (tests point it at a stand-in)
  // Telnet spot feed of the skimmer (loggers connect to it as to a DX cluster)
  bool spotServerEnabled = false;
  std::string spotServerBind = "127.0.0.1";
  int spotServerPort = 7300;
  bool spotServerCqOnly = true;   // spot only stations calling CQ, as a band map wants (issue #51)
  // Report decoded stations to PSK Reporter (needs myCall and myGrid)
  bool pskReporterEnabled = false;
  // DX cluster / band map
  bool clusterEnabled = false;
  std::string clusterHost;
  int clusterPort = 7300;
  std::string clusterLogin;       // blank = station callsign
  std::string clusterCommands;    // sent after login; ';' or newline separated
  bool clusterRttyOnly = true;    // only spots of the kind of mode in use (RTTY, PSK or Olivia; the name is from when there was RTTY alone)
  int clusterMaxAgeMin = 30;
  bool bandMapVisible = true;
  bool bandMapThisBand = false;
  bool sidebarLeft = false;       // band map and Skimmer sidebar at the start of the window
  bool modemOnly = true;          // hide band buttons, macros and the log row (a logger drives gtty)
  // callbook
  int callbookProvider = 0;       // 0 none, 1 QRZ.com XML (subscription), 2 HamQTH
  std::string callbookUser, callbookPass;
  // The password is in the system keyring and not written to the configuration file.
  // The window fills callbookPass in from there after loading (secret_store.h).
  bool callbookPassInKeyring = false;
  bool callbookAutoFill = true;   // fill Name / QTH / grid from the lookup
  // display
  double waterfallLoHz = 300, waterfallHiHz = 3000;
  int waterfallZoom = 1;   // 1, 2, 4 or 8: that fraction of the range is shown, around the signal tuned in
  // 0 follow the rig's sideband (high audio on the left in RTTY-L / LSB, like the rig's
  // RF scope), 1 low audio on the left, 2 low audio on the right
  int waterfallDirection = 0;
  int scopeStyle = 0;             // RTTY tuning scope: 0 oscilloscope (crossed bananas), 1 lines from the decoder's filters
  int fontSize = 12;
  int theme = 0;   // 0 follow system, 1 light, 2 dark

  static std::string configPath();   // ~/.config/gtty/gtty.conf: the profile index
  static std::string dataDir();
  void setDefaultPaths();            // fill empty logbook / SCP / session paths with their defaults
  void load();                       // load the active profile (Profiles::current())
  bool loadProfile(const std::string& name);  // load a named profile; false (defaults kept) if it has no file
  bool loadFrom(const std::string& path);
  void save() const;                 // save to this profile's file and make it the active profile
  bool saveTo(const std::string& path) const;
};

}  // namespace gtty
