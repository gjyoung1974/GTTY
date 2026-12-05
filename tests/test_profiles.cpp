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
  char tmpl[] = "/tmp/gtty-profiles-XXXXXX";
  const char* tmp = g_mkdtemp(tmpl);
  CHECK(tmp != nullptr);
  setenv("XDG_CONFIG_HOME", tmp, 1);
  setenv("XDG_DATA_HOME", tmp, 1);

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
  CHECK(c.modemOnly);                                  // modem-only view is the default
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
  c.bands[4].lastHz = 14091500;
  c.save();
  CHECK_EQ(Profiles::current(), std::string("Contest"));
  Settings again;
  again.load();
  CHECK_EQ(again.profile, std::string("Contest"));
  CHECK_EQ(again.rtty.baud, 75.0);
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

  TEST_MAIN_END();
}
