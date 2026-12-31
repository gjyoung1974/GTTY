// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Configuration profiles: storage layout, legacy migration, clone/rename/delete.
#include <glib.h>
#include <glib/gstdio.h>

#include <cstdlib>
#include <fstream>
#include <string>

#include "check.h"
#include "settings.h"

using namespace gtty;

int main() {
  // Point XDG dirs at a scratch directory before GLib caches them.
  const char* tmp = g_dir_make_tmp("gtty-profiles-XXXXXX", nullptr);   // under the system's temporary directory
  CHECK(tmp != nullptr);
  g_setenv("XDG_CONFIG_HOME", tmp, TRUE);
  g_setenv("XDG_DATA_HOME", tmp, TRUE);

  // Fresh install: only Default, which exists without a file.
  auto names = Profiles::list();
  CHECK_EQ(names.size(), size_t(1));
  CHECK_EQ(names[0], std::string("Default"));
  CHECK_EQ(Profiles::current(), std::string("Default"));
  CHECK(Profiles::exists("Default"));
  CHECK(!Profiles::exists("Contest"));

  // Name validation.
  CHECK(Profiles::validName("Contest"));
  CHECK(Profiles::validName("Field Day 2026"));
  CHECK(!Profiles::validName(""));
  CHECK(!Profiles::validName(".hidden"));
  CHECK(!Profiles::validName("a/b"));
  CHECK(!Profiles::validName("tab\there"));
  CHECK(!Profiles::validName(" padded"));

  // Legacy single-file gtty.conf becomes the Default profile.
  {
    std::ofstream f(Settings::configPath());
    f << "[rtty]\nbaud=50\n\n[station]\ncall=N0CALL\n";
  }
  Settings s;
  s.load();
  CHECK_EQ(s.profile, std::string("Default"));
  CHECK_EQ(s.rtty.baud, 50.0);
  CHECK(!s.spectralAfc);
  CHECK(!s.adaptiveNotch);
  CHECK(!s.lockTones);
  CHECK_EQ(s.myCall, std::string("N0CALL"));
  CHECK(g_file_test(Profiles::path("Default").c_str(), G_FILE_TEST_IS_REGULAR));
  CHECK_EQ(Profiles::current(), std::string("Default"));
  CHECK(!s.logDbPath.empty());

  // Clone carries the settings; saving the clone makes it current.
  std::string err;
  CHECK(Profiles::clone("Default", "Contest", err));
  CHECK(!Profiles::clone("Default", "Contest", err));   // already exists
  CHECK(!Profiles::clone("Nope", "Other", err));        // no source
  CHECK(!Profiles::clone("Default", "bad/name", err));
  Settings c;
  CHECK(c.loadProfile("Contest"));
  CHECK_EQ(c.rtty.baud, 50.0);
  c.rtty.baud = 75;
  c.spectralAfc = true;
  c.adaptiveNotch = true;
  c.lockTones = true;
  CHECK(c.modemOnly);                                  // modem-only view is the default
  CHECK(!c.sidebarLeft);                               // the sidebar is on the right by default
  CHECK_EQ(c.bands[4].lastHz, 0.0);                    // 20m, not visited yet
  // PSK31: RTTY until chosen, with its own band frequencies and rig mode on TX.
  CHECK(c.rxMode == RxMode::Rtty);
  CHECK_EQ(c.bands[4].pskHz, 14070000.0);
  CHECK_EQ(c.bands[4].pskLastHz, 0.0);
  CHECK(c.tx.pskTxMode.empty());
  c.rxMode = RxMode::Psk31;
  c.pskCarrierHz = 1234;
  c.bands[4].pskHz = 14071000;
  c.bands[4].pskLastHz = 14072500;
  c.tx.pskTxMode = "PKTUSB";
  c.tx.pskPreamble = 48;
  c.modemOnly = false;
  c.sidebarLeft = true;
  c.scopeStyle = 1;
  c.bands[4].lastHz = 14091500;
  // Olivia has its own band frequencies and memory; PSK and Olivia their own level, macros and options.
  CHECK_EQ(c.bands[4].oliviaHz, 14071500.0);
  CHECK_EQ(c.bands[4].presetFor(RxMode::Rtty), 14080000.0);
  CHECK_EQ(c.bands[4].presetFor(RxMode::Qpsk31), 14071000.0);
  CHECK_EQ(c.bands[4].presetFor(RxMode::Contestia8_250), 14071500.0);
  // CW: its own tone, band frequencies and memory.
  CHECK_EQ(c.cwToneHz, 700.0);
  CHECK_EQ(c.bands[4].presetFor(RxMode::Cw), 14030000.0);
  CHECK(&c.carrierFor(RxMode::Cw) == &c.cwToneHz && &c.carrierFor(RxMode::Psk31) == &c.pskCarrierHz);
  {
    // Into CW: to the CW preset, or where CW last was; a dial below the digital modes stays.
    BandPreset b{"20m", 14080000, 0, 14070000, 0, 14071500, 0, 14030000};
    CHECK_EQ(b.dialForCw(14080000, 0), 14030000.0);
    CHECK_EQ(b.dialForCw(14070000, 14025500), 14025500.0);
    CHECK_EQ(b.dialForCw(14080000, 14080000), 14030000.0);   // a memory left in the RTTY segment
    CHECK_EQ(b.dialForCw(14041000, 14025500), 0.0);
    b.cwHz = 0;
    CHECK_EQ(b.dialForCw(14080000, 0), 0.0);
  }
  c.cwToneHz = 600;
  c.bands[4].cwHz = 14025000;
  c.bands[4].lastFor(RxMode::Cw) = 14012300;
  CHECK_EQ(c.tx.pskLevel, c.tx.afskLevel);   // a file from before the level existed keeps the AFSK level
  CHECK(c.textMacros[0].text.find("de <MYCALL>") != std::string::npos);
  CHECK(&c.macrosFor(RxMode::Olivia8_250) == &c.textMacros && &c.macrosFor(RxMode::Rtty) == &c.macros);
  CHECK(&c.macrosFor(RxMode::Cw) == &c.cwMacros);
  CHECK(c.cwMacros[1].text.find("5NN <XCHG>") != std::string::npos);
  c.bands[4].oliviaHz = 14106500;
  c.bands[4].lastFor(RxMode::Olivia8_250) = 14107000;
  c.tx.afskLevel = 0.8f;
  c.tx.pskLevel = 0.25f;
  c.tx.pskPostamble = 40;
  c.tx.oliviaEdgeTones = false;
  c.pskAfcRangeHz = 8;
  c.oliviaSearchHz = 100;
  c.oliviaHoldBlocks = 1;
  c.waterfallZoom = 4;
  c.textMacros[0] = {"CQ psk", "<TX>cq cq de <MYCALL> k <RX>"};
  c.cwMacros[0] = {"CQ WW", "<TX>CQ WW <MYCALL><RX>"};
  c.save();
  CHECK_EQ(Profiles::current(), std::string("Contest"));
  Settings again;
  again.load();
  CHECK_EQ(again.profile, std::string("Contest"));
  CHECK_EQ(again.rtty.baud, 75.0);
  CHECK(again.spectralAfc);
  CHECK(again.adaptiveNotch);
  CHECK(again.lockTones);
  CHECK(again.sidebarLeft);
  CHECK_EQ(again.scopeStyle, 1);
  CHECK(!again.modemOnly);                             // modem-only view and band memory persist
  CHECK_EQ(again.bands[4].lastHz, 14091500.0);
  CHECK_EQ(again.bands[3].lastHz, 0.0);
  CHECK(again.rxMode == RxMode::Psk31);
  CHECK_EQ(again.pskCarrierHz, 1234.0);
  CHECK_EQ(again.bands[4].pskHz, 14071000.0);
  CHECK_EQ(again.bands[4].pskLastHz, 14072500.0);
  CHECK_EQ(again.bands[4].hz, 14080000.0);             // the RTTY preset is its own
  CHECK_EQ(again.tx.pskTxMode, std::string("PKTUSB"));
  CHECK(again.tx.txMode.empty());
  CHECK_EQ(again.tx.pskPreamble, 48);
  CHECK_EQ(again.bands[4].oliviaHz, 14106500.0);
  CHECK_EQ(again.bands[4].oliviaLastHz, 14107000.0);
  CHECK_EQ(again.bands[4].pskLastHz, 14072500.0);      // PSK's memory is not Olivia's
  CHECK_EQ(again.tx.pskLevel, 0.25f);
  CHECK_EQ(again.tx.afskLevel, 0.8f);
  CHECK_EQ(again.tx.pskPostamble, 40);
  CHECK(!again.tx.oliviaEdgeTones);
  CHECK_EQ(again.pskAfcRangeHz, 8.0);
  CHECK_EQ(again.oliviaSearchHz, 100.0);
  CHECK_EQ(again.oliviaHoldBlocks, 1);
  CHECK_EQ(again.cwToneHz, 600.0);
  CHECK_EQ(again.pskCarrierHz, 1234.0);                // the PSK carrier is not the CW tone
  CHECK_EQ(again.bands[4].cwHz, 14025000.0);
  CHECK_EQ(again.bands[4].cwLastHz, 14012300.0);
  {   // CW as the mode in use comes back after a restart
    again.rxMode = RxMode::Cw;
    again.save();
    Settings cw;
    cw.load();
    CHECK(cw.rxMode == RxMode::Cw);
    cw.rxMode = RxMode::Psk31;
    cw.save();
  }
  CHECK_EQ(again.waterfallZoom, 4);
  CHECK_EQ(again.textMacros[0].label, std::string("CQ psk"));
  CHECK_EQ(again.cwMacros[0].text, std::string("<TX>CQ WW <MYCALL><RX>"));
  CHECK_EQ(again.textMacros[1].label, std::string("ANS"));   // and the other sets are as they were
  CHECK_EQ(again.macros[0].label, std::string("CQ"));   // RTTY's set is untouched
  // Every mode comes back as it was saved.
  for (const auto& i : kModemTable) {
    again.rxMode = i.mode;
    again.save();
    Settings back;
    back.load();
    CHECK(back.rxMode == i.mode);
  }
  again.rxMode = RxMode::Psk31;
  again.save();
  Settings def;
  CHECK(def.loadProfile("Default"));
  CHECK_EQ(def.rtty.baud, 50.0);                       // the source is untouched

  // Rename follows the active profile; Default is immutable.
  CHECK(Profiles::rename("Contest", "Field Day", err));
  CHECK_EQ(Profiles::current(), std::string("Field Day"));
  CHECK(!Profiles::exists("Contest"));
  CHECK(Profiles::exists("Field Day"));
  CHECK(!Profiles::rename("Default", "Main", err));
  CHECK(!Profiles::rename("Field Day", "Default", err));

  // Listing: Default first, then case-insensitive order.
  CHECK(Profiles::clone("Default", "beta", err));
  CHECK(Profiles::clone("Default", "Alpha", err));
  names = Profiles::list();
  CHECK_EQ(names.size(), size_t(4));
  CHECK_EQ(names[0], std::string("Default"));
  CHECK_EQ(names[1], std::string("Alpha"));
  CHECK_EQ(names[2], std::string("beta"));
  CHECK_EQ(names[3], std::string("Field Day"));

  // Deleting the active profile falls back to Default.
  CHECK(Profiles::remove("Field Day", err));
  CHECK_EQ(Profiles::current(), std::string("Default"));
  CHECK(!Profiles::remove("Default", err));
  CHECK(!Profiles::remove("Field Day", err));
  CHECK(Profiles::remove("beta", err));
  CHECK(Profiles::remove("Alpha", err));
  CHECK_EQ(Profiles::list().size(), size_t(1));

  // Profiles::current() ignores a dangling name.
  Profiles::setCurrent("Gone");
  CHECK_EQ(Profiles::current(), std::string("Default"));


  // Tone presets: an exact match, a normal preset with Rev ticked, and anything else.
  CHECK_EQ(tonePresetIndex(2125, 2295), 1);
  CHECK_EQ(tonePresetIndex(2295, 2125), 1);   // the standard pair, reversed with the Rev box
  CHECK_EQ(tonePresetIndex(2125, 1955), 2);
  CHECK_EQ(tonePresetIndex(1955, 2125), 0);   // not a preset: Custom
  CHECK_EQ(tonePresetIndex(1000, 1170), 0);

  // Decoder slots. A file from before the ML engine has four: slot 3 was codec2's. What
  // it says about codec2 stays with codec2 (now slot 4); the ML engine gets its defaults.
  {
    const std::string old = std::string(tmp) + "/before-ml.conf";
    {
      std::ofstream f(old);
      f << "[decoders]\nenabled_2=false\nenabled_3=true\nshow_3=true\nvotes_3=true\n";
    }
    Settings s;
    CHECK(s.loadFrom(old));
    CHECK_EQ(s.decoders.size(), size_t(5));
    CHECK(!s.decoders[2].enabled);                                                    // the Correlator, as saved
    CHECK(s.decoders[3].enabled && s.decoders[3].votes && !s.decoders[3].show);       // ML: defaults
    CHECK(s.decoders[4].enabled && s.decoders[4].votes && s.decoders[4].show);        // codec2, as saved for slot 3
    // Saved again it has five slots and reads back the same.
    s.decoders[3].show = true;
    s.decoders[4].votes = false;
    CHECK(s.saveTo(old));
    Settings again;
    CHECK(again.loadFrom(old));
    CHECK(!again.decoders[2].enabled);
    CHECK(again.decoders[3].enabled && again.decoders[3].show);
    CHECK(again.decoders[4].enabled && !again.decoders[4].votes);
  }

  // Online logbooks: read back as saved; a key that is in the keyring is not written.
  {
    const std::string path = std::string(tmp) + "/uploads.conf";
    Settings s;
    CHECK_EQ(s.lotwUpload, 0);
    CHECK_EQ(s.qrzLogUpload, 0);
    CHECK_EQ(s.wavelogUpload, 0);
    CHECK_EQ(s.wrlUpload, 0);                           // nothing is sent anywhere until it is asked for
    s.lotwUpload = 1;
    s.tqslPath = "/opt/tqsl/bin/tqsl";
    s.lotwLocation = "Home QTH";
    s.qrzLogUpload = 2;
    s.qrzLogKey = "ABCD-1234";
    s.wavelogUpload = 1;
    s.wavelogUrl = "https://log.example.org";
    s.wavelogKey = "wl2_secret";
    s.wavelogKeyInKeyring = true;
    s.wavelogStationId = 3;
    s.wrlUpload = 1;
    s.wrlKey = "wrl_live_secret";
    s.wrlKeyInKeyring = true;
    s.wrlLogbook = "POTA 2026";
    s.contestId = "CQ-WPX-RTTY";
    s.contestSince = "2026-02-14";
    s.contestExchange = "#";
    s.cabLocation = "MI";
    s.cabOperator = "MULTI-OP";
    s.cabAssisted = true;
    s.cabPower = "HIGH";
    s.cabAddress = "1 Main St;Anytown";
    s.n1mmEnabled = true;
    s.n1mmHost = "192.168.1.255";
    s.n1mmPort = 12061;
    s.n1mmSendRadio = false;
    CHECK(s.saveTo(path));
    Settings r;
    CHECK(r.loadFrom(path));
    CHECK_EQ(r.contestId, std::string("CQ-WPX-RTTY"));
    CHECK_EQ(r.contestSince, std::string("2026-02-14"));
    CHECK_EQ(r.contestExchange, std::string("#"));
    CHECK_EQ(r.cabLocation, std::string("MI"));
    CHECK_EQ(r.cabOperator, std::string("MULTI-OP"));
    CHECK(r.cabAssisted);
    CHECK_EQ(r.cabPower, std::string("HIGH"));
    CHECK_EQ(r.cabBand, std::string("ALL"));           // untouched: the default
    CHECK_EQ(r.cabAddress, std::string("1 Main St;Anytown"));
    CHECK(r.n1mmEnabled);
    CHECK_EQ(r.n1mmHost, std::string("192.168.1.255"));
    CHECK_EQ(r.n1mmPort, 12061);
    CHECK(r.n1mmSendContacts && !r.n1mmSendRadio);
    CHECK(!Settings().n1mmEnabled && Settings().contestId.empty());   // off until asked for
    CHECK_EQ(r.lotwUpload, 1);
    CHECK_EQ(r.tqslPath, std::string("/opt/tqsl/bin/tqsl"));
    CHECK_EQ(r.lotwLocation, std::string("Home QTH"));
    CHECK_EQ(r.qrzLogUpload, 2);
    CHECK_EQ(r.qrzLogKey, std::string("ABCD-1234"));    // no keyring said to hold it: it is in the file
    CHECK(!r.qrzLogKeyInKeyring);
    CHECK_EQ(r.wavelogUpload, 1);
    CHECK_EQ(r.wavelogUrl, std::string("https://log.example.org"));
    CHECK(r.wavelogKeyInKeyring && r.wavelogKey.empty());
    CHECK_EQ(r.wavelogStationId, 3);
    CHECK_EQ(r.wrlUpload, 1);
    CHECK(r.wrlKeyInKeyring && r.wrlKey.empty());
    CHECK_EQ(r.wrlLogbook, std::string("POTA 2026"));
    CHECK(r.wrlUrl.empty());
    std::ifstream f(path);
    const std::string file((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(file.find("wl2_secret") == std::string::npos);
    CHECK(file.find("wrl_live_secret") == std::string::npos);
    {
      std::ofstream bad(path);
      bad << "[lotw]\nupload=7\n[wavelog]\nstation_id=0\n";
    }
    Settings b;
    CHECK(b.loadFrom(path));
    CHECK_EQ(b.lotwUpload, 2);
    CHECK_EQ(b.wavelogStationId, 1);
  }

  TEST_MAIN_END();
}
