// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// A contest log in Cabrillo 3.0, the form the contest sponsors' robots take.
//
// The QSO line is the general one, which CQ WW RTTY, CQ WPX RTTY and the ARRL RTTY Roundup
// all use: frequency in kHz, mode, date, time, then for each side the callsign, the report
// and the exchange. An exchange of two parts ("05 CA") is two columns by its own space.
#pragma once
#include <string>
#include <vector>

#include "core/log/logbook.h"

namespace gtty {

struct CabrilloHeader {
  std::string contest;                         // CONTEST: CQ-WPX-RTTY
  std::string callsign;                        // the call used in the contest
  std::string location;                        // ARRL or RAC section, state or province; DX
  std::string categoryOperator = "SINGLE-OP";  // SINGLE-OP, MULTI-OP, CHECKLOG
  std::string categoryAssisted = "NON-ASSISTED";
  std::string categoryBand = "ALL";            // ALL, 160M .. 10M
  std::string categoryPower = "LOW";           // HIGH, LOW, QRP
  std::string categoryTransmitter = "ONE";     // ONE, TWO, UNLIMITED
  std::string categoryStation;                 // FIXED and so on; left out when blank
  std::string categoryOverlay;                 // CLASSIC, ROOKIE, TB-WIRES; left out when blank
  std::string claimedScore;                    // left out when blank
  std::string club, operators, name, email, gridLocator;
  std::vector<std::string> address;            // up to six lines
  std::vector<std::string> soapbox;
  std::string createdBy;                       // "gtty 1.2.3"
};

// "RY" for RTTY, "DG" for any other mode gtty has (Cabrillo has no closer name for them).
const char* cabrilloMode(const std::string& mode);
// The frequency column: kHz, from the frequency when there is one, else the bottom of the band.
int cabrilloKhz(const Qso& q);
// One "QSO: ..." line, without the line end. `transmitter` (0 or 1) is the last column,
// which multi-operator logs carry; -1 leaves it out.
std::string cabrilloQsoLine(const Qso& q, const std::string& myCall, int transmitter = -1);
// The whole log: header, the QSOs in the order given (oldest first is what the robots
// want), END-OF-LOG. Lines end in CR LF.
std::string cabrilloLog(const CabrilloHeader& h, const std::vector<Qso>& qsos);
bool writeCabrillo(const std::string& path, const CabrilloHeader& h, const std::vector<Qso>& qsos, std::string& err);

}  // namespace gtty
