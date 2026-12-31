// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// fldigi-compatible macro tags: <TX> <RX> <TX/RX> <MYCALL> <CALL> <NAME> <MYNAME>
// <QTH> <MYQTH> <LOC> <MYLOC> <RST> <MYRST> <CNTR> <INCR> <DECR> <XCHG> <LOG>
// <XIN> <XOUT> <FREQ> <MODE> <BAND> <CLRRX> <CLRTX> <TIME> <ZT> <ZD> <ZDT> <IZDT>
// <LT> <LD> <LDT> <ILDT> <VER> <CR> <CWID>
#pragma once
#include <string>
#include <vector>

namespace gtty {

struct MacroContext {
  std::string myCall, myName, myQth, myGrid;
  std::string call, name, qth, grid;
  std::string rstSent = "599", rstRcvd = "599";
  std::string exchSent, exchRcvd;
  int serial = 1;
  double freqHz = 0;        // the dial frequency, 0 when not known
  std::string mode, band;   // "RTTY", "20m"
};

struct MacroAction {
  enum class Type { Text, Tx, Rx, Log, ClearRx, ClearTx, IncSerial, DecSerial, CwId };
  Type type;
  std::string text;  // for Text
};

std::vector<MacroAction> expandMacro(const std::string& macro, const MacroContext& ctx);

// fldigi control codes embedded in text a logger queues over XML-RPC
// (text.add_tx). "^r" (or "^R") asks for a return to receive once the text has
// gone out; it is removed from the text and never transmitted.
struct TxControlText {
  std::string text;          // the text with the control codes removed
  bool returnToRx = false;   // a "^r" was present
};
TxControlText extractTxControls(const std::string& text);

// Default F1..F12 macro set for casual RTTY QSOs / contesting.
struct MacroDef { std::string label, text; };
std::vector<MacroDef> defaultMacros();
// The same buttons for PSK, Olivia and Contestia: upper and lower case, and no line of its
// own to end a transmission on (these modes print nothing on noise, and Olivia sends a
// character in about a third of a second).
std::vector<MacroDef> defaultTextMacros();
// CW, for contesting: as short as the code is slow, the report cut to 5NN, one button for
// each thing said while running and while searching, and the fills.
std::vector<MacroDef> defaultCwMacros();

}  // namespace gtty
