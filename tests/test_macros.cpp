// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/macros.h"
#include "check.h"

using namespace gtty;

int main() {
  MacroContext ctx;
  ctx.myCall = "N0CALL"; ctx.call = "W1AW"; ctx.serial = 7; ctx.rstSent = "599";
  auto acts = expandMacro("<TX><CALL> <RST> <CNTR> <CNTR> <CALL>\n<RX><LOG>", ctx);
  CHECK_EQ(acts.size(), size_t(4));
  CHECK(acts[0].type == MacroAction::Type::Tx);
  CHECK(acts[1].type == MacroAction::Type::Text);
  CHECK_EQ(acts[1].text, std::string("W1AW 599 007 007 W1AW\n"));
  CHECK(acts[2].type == MacroAction::Type::Rx);
  CHECK(acts[3].type == MacroAction::Type::Log);
  auto cw = expandMacro("<TX>73<CWID><RX>", ctx);
  CHECK_EQ(cw.size(), size_t(4));
  CHECK(cw[2].type == MacroAction::Type::CwId);
  // fldigi "^r" in logger text: removed, and flagged as a return to receive.
  auto t = extractTxControls("\nCQ TEST N0CALL N0CALL CQ^r");
  CHECK_EQ(t.text, std::string("\nCQ TEST N0CALL N0CALL CQ"));
  CHECK(t.returnToRx);
  auto t2 = extractTxControls("A^RB^r");
  CHECK_EQ(t2.text, std::string("AB"));
  CHECK(t2.returnToRx);
  auto t3 = extractTxControls("5^2 ^");
  CHECK_EQ(t3.text, std::string("5^2 ^"));
  CHECK(!t3.returnToRx);
  // The station's frequency, mode and band, the exchanges, and fldigi's time tags.
  ctx.freqHz = 14085500; ctx.mode = "RTTY"; ctx.band = "20m"; ctx.exchSent = "05"; ctx.exchRcvd = "14";
  auto f = expandMacro("QRG <FREQ> <mode> <BAND> <XOUT>/<XIN>", ctx);
  CHECK_EQ(f.size(), size_t(1));
  CHECK_EQ(f[0].text, std::string("QRG 14085.50 RTTY 20m 05/14"));
  ctx.freqHz = 0;
  CHECK_EQ(expandMacro("<FREQ>", ctx).size(), size_t(0));
  auto zt = expandMacro("<ZT>|<ZD>|<IZDT>|<LT>|<LD>|<LDT>|<ILDT>|<VER>", ctx)[0].text;
  CHECK_EQ(zt.find('<'), std::string::npos);
  CHECK(zt.size() > 5 && zt[4] == 'Z');                      // HHMMZ
  CHECK_EQ(zt.substr(6, 12).back(), 'Z');                    // YYYY-MM-DD Z
  CHECK_EQ(zt.substr(19, 17)[10], 'T');                      // YYYY-MM-DDTHH:MMZ
  auto d = defaultMacros();
  CHECK_EQ(d.size(), size_t(12));
  // CW, for contesting: every button keys and unkeys, sends capitals and what has a Morse
  // code, and the exchange is the contest's after a cut report.
  {
    const auto cw = defaultCwMacros();
    CHECK_EQ(cw.size(), size_t(12));
    MacroContext c;
    c.myCall = "N0CALL";
    c.call = "K1ABC";
    c.exchSent = "042";
    auto sent = [&](size_t i) {
      std::string text;
      const auto acts = expandMacro(cw[i].text, c);
      CHECK(!acts.empty() && acts.front().type == MacroAction::Type::Tx);
      bool rx = false;
      for (const auto& a : acts) {
        if (a.type == MacroAction::Type::Text) text += a.text;
        if (a.type == MacroAction::Type::Rx) rx = true;
        if (a.type == MacroAction::Type::Log) CHECK(rx);   // logged once it has been sent
      }
      CHECK(rx);
      for (char ch : text)
        CHECK(ch == ' ' || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '?' || ch == '/');
      return text;
    };
    for (size_t i = 0; i < cw.size(); ++i) CHECK(!sent(i).empty());
    CHECK_EQ(cw[0].label, std::string("CQ"));               // Auto CQ repeats the first button
    CHECK_EQ(sent(0), std::string("CQ TEST N0CALL N0CALL"));
    CHECK_EQ(sent(1), std::string("K1ABC 5NN 042"));
    CHECK_EQ(sent(2), std::string("TU N0CALL"));
    CHECK_EQ(sent(3), std::string("N0CALL"));
    CHECK_EQ(sent(4), std::string("TU 5NN 042"));
    CHECK_EQ(sent(5), std::string("042 042"));
    auto logs = [&](size_t i) {
      for (const auto& a : expandMacro(cw[i].text, c)) if (a.type == MacroAction::Type::Log) return true;
      return false;
    };
    CHECK(logs(2) && logs(4) && logs(11));
    CHECK(!logs(0) && !logs(1) && !logs(3));
  }
  TEST_MAIN_END();
}
