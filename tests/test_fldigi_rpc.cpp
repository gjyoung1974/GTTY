// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The fldigi XML-RPC methods against a stand-in for the window: what each returns, what
// it asks of the host, and that every method system.listMethods names is answered.
#include <set>
#include <string>
#include <vector>

#include "core/net/fldigi_rpc.h"
#include "core/net/contest_clicks.h"
#include "check.h"

using namespace gtty;
using V = xmlrpc::Value;

namespace {

struct FakeHost : FldigiHost {
  ModemMode mode_ = ModemMode::Rtty;
  double shift = 170, carrier = 2210, afcOffset = 0, dial = 14080000, squelchLevel = 0, notch = 0;
  bool afcOn = true, rev = false, tx = false, usb = false, haveRig = false;
  std::string rigModeName = "RTTY", rx = "CQ CQ DE W1AW K", txText;
  std::string fields[7];
  int serialNo = 1, macro = -1, logCleared = 0, aborted = 0;
  ContestClicks clicks;

  ModemMode mode() const override { return mode_; }
  bool setMode(ModemMode m) override { mode_ = m; return true; }
  double rttyShiftHz() const override { return shift; }
  double afcRangeHz() const override { return 60; }
  double carrierHz(bool tracked) const override { return carrier + (tracked ? afcOffset : 0); }
  void setCarrier(double hz) override { carrier = hz; }
  bool afc() const override { return afcOn; }
  void setAfc(bool on) override { afcOn = on; }
  double squelch() const override { return squelchLevel; }
  void setSquelch(double level) override { squelchLevel = level; }
  bool reverse() const override { return rev; }
  void setReverse(bool on) override { rev = on; }
  double dialHz() const override { return dial; }
  void setDial(double hz) override { dial = hz; }
  bool upperSideband() const override { return usb; }
  std::string rigName() const override { return haveRig ? "Yaesu FT-710" : "none"; }
  std::string rigMode() const override { return rigModeName; }
  void setRigMode(const std::string& m) override { rigModeName = m; }
  int rigBandwidthHz() const override { return haveRig ? 500 : 0; }
  double notchHz() const override { return notch; }
  void setNotch(double hz) override { notch = hz; }
  bool transmitting() const override { return tx; }
  void startTx() override { tx = true; }
  void stopTx() override { tx = false; }
  void abortTx() override { tx = false; ++aborted; }
  void runMacro(int index) override { macro = index; }
  int macroCount() const override { return 12; }
  const std::string& rxText() const override { return rx; }
  void clearRx() override { rx.clear(); }
  void addTx(const std::string& text) override { txText += text; }
  void clearTx() override { txText.clear(); }
  bool hasUnsentTx() const override { return !txText.empty(); }
  void transmitContestText(const std::string& text) override { txText = text; tx = true; }
  std::string contestClicks(const std::string& cursor) const override { return clicks.read(cursor); }
  std::string field(Field f) const override { return fields[static_cast<int>(f)]; }
  void setField(Field f, const std::string& v) override { fields[static_cast<int>(f)] = v; }
  int serial() const override { return serialNo; }
  void setSerial(int n) override { serialNo = n; }
  double signalHz() const override { return dial - 2125; }
  void clearLog() override { ++logCleared; for (auto& f : fields) f.clear(); }
};

bool throws(FldigiRpc& rpc, const std::string& m, const std::vector<V>& p = {}) {
  try { rpc.call(m, p); } catch (const std::exception&) { return true; }
  return false;
}

}  // namespace

int main() {
  FakeHost h;
  FldigiRpc rpc(h);
  auto S = [&](const std::string& m, const std::vector<V>& p = {}) { return rpc.call(m, p).asString(); };
  auto I = [&](const std::string& m, const std::vector<V>& p = {}) { return rpc.call(m, p).asInt(); };
  auto D = [&](const std::string& m, const std::vector<V>& p = {}) { return rpc.call(m, p).asDouble(); };
  auto B = [&](const std::string& m, const std::vector<V>& p = {}) { return rpc.call(m, p).asBool(); };

  CHECK(throws(rpc, "gtty.transmit_text"));
  CHECK(throws(rpc, "gtty.transmit_text", {V::string("")}));
  CHECK(throws(rpc, "gtty.transmit_text", {V::integer(123)}));
  CHECK(throws(rpc, "gtty.transmit_text", {V::string(std::string("A\0B", 3))}));
  h.mode_ = ModemMode::Psk31;
  CHECK(throws(rpc, "gtty.transmit_text", {V::string("CQ")}));
  h.mode_ = ModemMode::Rtty;
  h.tx = true;
  CHECK(throws(rpc, "gtty.transmit_text", {V::string("CQ")}));
  h.tx = false;
  h.txText = "existing";
  CHECK(throws(rpc, "gtty.transmit_text", {V::string("CQ")}));
  CHECK_EQ(h.txText, std::string("existing"));
  h.txText.clear();
  rpc.call("gtty.transmit_text", {V::string("CQ ^r <TX>")});
  CHECK_EQ(h.txText, std::string("CQ ^r <TX>"));
  CHECK(h.tx);
  h.tx = false;
  h.txText.clear();

  // Double-click event stream: independent readers, repetition, restart and overflow.
  {
    CHECK_EQ(classifyContestClick("", "SP6ABC"), std::string("call"));
    CHECK_EQ(classifyContestClick("SP6ABC 599 ", "001"), std::string("exchange"));
    CHECK_EQ(classifyContestClick("SP6ABC 5NN 001 ", "AB12"), std::string("exchange"));
    for (const std::string stop : {"DE", "TU", "CQ", "QRZ", "K", "SK", "QSL"}) {
      // Clicked, DE and SK are Delaware and Saskatchewan; the others are never an exchange.
      const std::string clicked = stop == "DE" || stop == "SK" ? "exchange" : "";
      CHECK_EQ(classifyContestClick("SP6ABC 599 123 123 ", stop), clicked);
      CHECK_EQ(classifyContestClick("SP6ABC 5NN ", stop), clicked);
      CHECK_EQ(classifyContestClick("SP6ABC 599 123 " + stop + " ", "123"), std::string(""));
    }
    // DE and SK before the word end the exchange: what follows them is a callsign again.
    CHECK_EQ(classifyContestClick("SP6ABC 599 001 DE ", "SP9ABC"), std::string("call"));
    CHECK_EQ(classifyContestClick("SP6ABC 599 001 SK ", "SP9ABC"), std::string("call"));
    CHECK_EQ(classifyContestClick("W1AW 599 ", "DE"), std::string("exchange"));
    CHECK_EQ(classifyContestClick("VE5XX 599 ", "sk"), std::string("exchange"));
    CHECK_EQ(classifyContestClick("SP6ABC 599 123 ", "k"), std::string(""));
    CHECK_EQ(classifyContestClick("SP6ABC 599 123 123 ", "AB12"), std::string("exchange"));
    CHECK_EQ(classifyContestClick("SP6ABC 599 123 123 123 ", "AB12"), std::string(""));
    CHECK_EQ(contestClickAt("SP6ABC ", "599K", 3).kind, std::string(""));
    CHECK_EQ(classifyContestClick("SP6ABC ", "599"), std::string(""));
    CHECK_EQ(classifyContestClick("SP6ABC 599 001 TU ", "SP9ABC"), std::string("call"));
    CHECK_EQ(contestClickAt("SP6ABC ", "599123", 1).kind, std::string(""));
    CHECK_EQ(contestClickAt("SP6ABC ", "599123", 4).kind, std::string("exchange"));
    CHECK_EQ(contestClickAt("SP6ABC ", "599123", 4).word, std::string("123"));
    CHECK_EQ(contestClickAt("SP6ABC ", "5NNAB12", 4).word, std::string("AB12"));
    const std::string initial = S("gtty.get_contest_clicks", {V::string("")});
    const auto first = initial.find('|'), second = initial.find('|', first + 1);
    const std::string cursor = initial.substr(first + 1, second - first - 1) + ":0";
    h.clicks.append("call", "SP6ABC");
    h.clicks.append("call", "SP6ABC");
    h.clicks.append("exchange", "001");
    const std::string events = S("gtty.get_contest_clicks", {V::string(cursor)});
    CHECK(events.find("|3|ok\n1|call|SP6ABC\n2|call|SP6ABC\n3|exchange|001") != std::string::npos);
    CHECK_EQ(S("gtty.get_contest_clicks", {V::string(cursor)}), events);
    CHECK(S("gtty.get_contest_clicks", {V::string("old:0")}).find("|reset") != std::string::npos);
    for (int i = 0; i < 256; ++i) h.clicks.append("exchange", "1");
    CHECK(S("gtty.get_contest_clicks", {V::string(cursor)}).find("|overflow") != std::string::npos);
  }

  // ----------------------------------------------- the method list
  // Every method named is answered (an argument of the wrong type would be another error
  // than "unknown method"), and none is named twice.
  {
    const auto& names = FldigiRpc::methods();
    CHECK(names.size() > 100);
    CHECK_EQ(std::set<std::string>(names.begin(), names.end()).size(), names.size());
    V listed = rpc.call("system.listMethods", {});
    CHECK(listed.type == V::Type::Array);
    CHECK_EQ(listed.arr.size(), names.size());
    for (const auto& n : names) {
      FakeHost fresh;
      FldigiRpc r(fresh);
      std::string what;
      try { r.call(n, {V::string("RTTY"), V::integer(0)}); }
      catch (const std::exception& e) { what = e.what(); }
      if (what.find("unknown method") != std::string::npos) std::fprintf(stderr, "listed but not answered: %s\n", n.c_str());
      CHECK(what.find("unknown method") == std::string::npos);
    }
    CHECK_EQ(rpc.call("fldigi.list", {}).arr.size(), names.size());
    CHECK(throws(rpc, "modem.no_such_method"));
    CHECK_EQ(S("fldigi.name"), std::string("gtty"));
    CHECK(S("fldigi.name_version").rfind("gtty ", 0) == 0);
    CHECK(rpc.call("fldigi.version_struct", {}).type == V::Type::Struct);
  }

  // ----------------------------------------------- the modem
  CHECK_EQ(S("modem.get_name"), std::string("RTTY"));
  CHECK_EQ(S("modem.get_mode"), std::string("RTTY"));
  CHECK_EQ(S("modem.get_submode"), std::string(""));
  CHECK_EQ(I("modem.get_bandwidth"), 170);
  CHECK_EQ(I("modem.get_afc_search_range"), 60);
  CHECK_EQ(rpc.call("modem.get_names", {}).arr.size(), kModemCount);
  // set_by_name answers with the name it had, and refuses one gtty has no modem for.
  CHECK_EQ(S("modem.set_by_name", {V::string("BPSK31")}), std::string("RTTY"));
  CHECK(h.mode_ == ModemMode::Psk31);
  CHECK_EQ(S("modem.get_name"), std::string("BPSK31"));
  CHECK_EQ(S("modem.get_mode"), std::string("PSK"));
  CHECK_EQ(S("modem.get_submode"), std::string("PSK31"));
  CHECK_EQ(I("modem.get_id"), static_cast<int64_t>(modemInfo(ModemMode::Psk31).fldigiId));
  CHECK_EQ(I("modem.get_bandwidth"), 31);
  CHECK(throws(rpc, "modem.set_by_name", {V::string("THOR-16")}));
  CHECK(h.mode_ == ModemMode::Psk31);
  CHECK_EQ(S("modem.set_by_name", {V::string("OLIVIA-8/250")}), std::string("BPSK31"));
  CHECK_EQ(I("modem.get_bandwidth"), 250);
  // CW (receive only) is a modem a logger can choose and reads back as fldigi's.
  CHECK_EQ(S("modem.set_by_name", {V::string("CW")}), std::string("OLIVIA-8/250"));
  CHECK(h.mode_ == ModemMode::Cw);
  CHECK_EQ(S("modem.get_name"), std::string("CW"));
  CHECK_EQ(S("modem.get_mode"), std::string("CW"));
  CHECK_EQ(S("modem.get_submode"), std::string(""));
  CHECK_EQ(I("modem.get_id"), 1);
  CHECK_EQ(S("modem.set_by_name", {V::string("OLIVIA-8/250")}), std::string("CW"));
  // The carrier is read where AFC has it, and moved from where it was set.
  h.carrier = 1500; h.afcOffset = 7;
  CHECK_EQ(I("modem.get_carrier"), 1507);
  CHECK_EQ(I("modem.set_carrier", {V::integer(1000)}), 1000);
  CHECK_EQ(I("modem.inc_carrier", {V::integer(-50)}), 950);
  CHECK_EQ(h.carrier, 950.0);

  // ----------------------------------------------- frequency, transmit, switches
  CHECK_EQ(D("main.get_frequency"), 14080000.0);
  CHECK_EQ(D("main.set_frequency", {V::number(7040000)}), 14080000.0);   // the old one
  CHECK_EQ(D("rig.get_frequency"), 7040000.0);
  CHECK_EQ(D("main.inc_frequency", {V::number(500)}), 7040500.0);        // the new one
  CHECK_EQ(D("rig.set_frequency", {V::number(14080000)}), 7040500.0);
  CHECK_EQ(S("main.get_trx_status"), std::string("rx"));
  rpc.call("main.tx", {});
  CHECK(h.tx);
  CHECK_EQ(S("main.get_trx_status"), std::string("tx"));
  CHECK_EQ(S("main.get_trx_state"), std::string("TX"));
  rpc.call("main.rx", {});
  CHECK(!h.tx);
  rpc.call("main.tx", {});
  rpc.call("main.abort", {});
  CHECK(!h.tx);
  CHECK_EQ(h.aborted, 1);
  rpc.call("main.tune", {});   // accepted, and does not key
  CHECK(!h.tx);

  CHECK(B("main.get_afc"));
  CHECK(B("main.set_afc", {V::boolean(false)}));     // was on
  CHECK(!h.afcOn);
  CHECK(!B("main.toggle_afc"));                      // was off
  CHECK(h.afcOn);
  CHECK(!B("main.get_squelch"));
  CHECK(!B("main.set_squelch", {V::boolean(true)}));
  CHECK_EQ(h.squelchLevel, 0.5);                     // switched on from off: the middle
  CHECK_EQ(D("main.set_squelch_level", {V::number(30)}), 50.0);
  CHECK_EQ(D("main.get_squelch_level"), 30.0);
  CHECK(B("main.set_squelch", {V::boolean(true)}));  // already on: the level stays
  CHECK_EQ(D("main.get_squelch_level"), 30.0);
  rpc.call("main.set_squelch_level", {V::number(250)});
  CHECK_EQ(h.squelchLevel, 1.0);                     // clamped
  CHECK(B("main.toggle_squelch"));
  CHECK_EQ(h.squelchLevel, 0.0);
  CHECK(!B("main.set_reverse", {V::boolean(true)}));
  CHECK(h.rev);
  CHECK(B("main.toggle_reverse"));
  CHECK(!h.rev);
  CHECK_EQ(S("main.get_sideband"), std::string("LSB"));
  h.usb = true;
  CHECK_EQ(S("main.get_sideband"), std::string("USB"));
  rpc.call("main.run_macro", {V::integer(3)});
  CHECK_EQ(h.macro, 3);
  CHECK_EQ(I("main.get_max_macro_id"), 11);

  // ----------------------------------------------- text
  CHECK_EQ(I("text.get_rx_length"), 15);
  {
    V v = rpc.call("text.get_rx", {V::integer(3), V::integer(2)});
    CHECK(v.type == V::Type::Base64);
    CHECK_EQ(v.s, std::string("CQ"));
    // Out of range: what there is, never past the end.
    CHECK_EQ(rpc.call("text.get_rx", {V::integer(9), V::integer(100)}).s, std::string("W1AW K"));
    CHECK_EQ(rpc.call("text.get_rx", {V::integer(-5), V::integer(2)}).s, std::string("CQ"));
    CHECK_EQ(rpc.call("text.get_rx", {V::integer(100), V::integer(5)}).s, std::string(""));
    CHECK_EQ(rpc.call("text.get_rx", {V::integer(13), V::integer(-1)}).s, std::string(" K"));
  }
  rpc.call("text.add_tx", {V::string("W1AW DE N0CALL ")});
  rpc.call("text.add_tx_bytes", {V::string("K^r")});
  CHECK_EQ(h.txText, std::string("W1AW DE N0CALL K^r"));
  rpc.call("text.clear_tx", {});
  CHECK(h.txText.empty());
  rpc.call("text.clear_rx", {});
  CHECK_EQ(I("text.get_rx_length"), 0);

  // ----------------------------------------------- the log row
  rpc.call("log.set_call", {V::string("w1aw/p")});
  CHECK_EQ(S("log.get_call"), std::string("W1AW/P"));
  rpc.call("log.set_name", {V::string("Hiram")});
  rpc.call("log.set_rst_in", {V::string("579")});
  rpc.call("log.set_rst_out", {V::string("589")});
  rpc.call("log.set_exchange", {V::string("CT")});
  rpc.call("log.set_locator", {V::string("FN31pr")});
  rpc.call("log.set_qth", {V::string("Newington")});
  CHECK_EQ(S("log.get_name"), std::string("Hiram"));
  CHECK_EQ(S("log.get_rst_in"), std::string("579"));
  CHECK_EQ(S("log.get_rst_out"), std::string("589"));
  CHECK_EQ(S("log.get_exchange"), std::string("CT"));
  CHECK_EQ(S("log.get_locator"), std::string("FN31pr"));
  CHECK_EQ(S("log.get_qth"), std::string("Newington"));
  CHECK_EQ(S("log.get_serial_number"), std::string("001"));
  rpc.call("log.set_serial_number", {V::integer(42)});
  CHECK_EQ(S("log.get_serial_number_sent"), std::string("042"));
  CHECK_EQ(S("log.get_frequency"), std::string("14077.875"));   // the station's, in kHz
  CHECK_EQ(S("log.get_band"), std::string("20m"));
  CHECK_EQ(S("log.get_date_on").size(), size_t{8});
  CHECK_EQ(S("log.get_time_off").size(), size_t{4});
  rpc.call("log.clear", {});
  CHECK_EQ(h.logCleared, 1);
  CHECK_EQ(S("log.get_call"), std::string(""));

  // ----------------------------------------------- the rig
  CHECK_EQ(S("rig.get_name"), std::string("none"));
  h.haveRig = true;
  CHECK_EQ(S("rig.get_name"), std::string("Yaesu FT-710"));
  CHECK_EQ(S("rig.get_bandwidth"), std::string("500"));
  rpc.call("rig.set_name", {V::string("FT-710 (flrig)")});      // a logger's name for it stands
  CHECK_EQ(S("rig.get_name"), std::string("FT-710 (flrig)"));
  rpc.call("rig.set_mode", {V::string("PKTUSB")});
  CHECK_EQ(S("rig.get_mode"), std::string("PKTUSB"));
  CHECK_EQ(rpc.call("rig.get_modes", {}).arr.size(), size_t{6});
  CHECK_EQ(I("rig.get_notch"), 0);
  rpc.call("rig.set_notch", {V::integer(1800)});
  CHECK_EQ(I("rig.get_notch"), 1800);
  rpc.call("rig.set_notch", {V::integer(0)});
  CHECK_EQ(h.notch, 0.0);
  // Arguments left out read as nothing, not as a crash.
  rpc.call("log.set_call", {});
  CHECK_EQ(S("log.get_call"), std::string(""));

  TEST_MAIN_END();
}
