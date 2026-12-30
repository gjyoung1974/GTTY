// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Contests: the ones gtty knows by name, the exchange it sends in one, and the WPX prefix
// of a callsign. A contest is named by its Cabrillo CONTEST name ("CQ-WPX-RTTY"), which is
// what each QSO logged in it carries and what the log is exported under; a name that is not
// in the list works the same, with nothing filled in for it.
#pragma once
#include <string>
#include <vector>

namespace gtty {

// How a contest is scored (core/log/scoring.h). None: gtty logs it and does not score it.
enum class ContestScoring { None, CqWwRtty, CqWpxRtty, ArrlRttyRoundup };

struct ContestDef {
  const char* id;        // the Cabrillo CONTEST name
  const char* name;      // as shown
  const char* n1mmName;  // what N1MM Logger+ calls it in its UDP packets
  const char* exchange;  // the sent exchange to start from: see expandExchange()
  const char* hint;      // what the exchange is, for the settings
  ContestScoring scoring;
};

const std::vector<ContestDef>& contests();
// The entry for a Cabrillo name, case-blind; nullptr for one that is not in the list.
const ContestDef* findContest(const std::string& id);
// The name N1MM Logger+ gives a contest: the entry's, the Cabrillo name for one that is
// not in the list, "DX" (N1MM's general log) for none.
std::string n1mmContestName(const std::string& id);

// The exchange as sent: each '#' of the template stands for the serial number, three
// digits at least ("#" -> "001", "05 CA" as it is). A blank template is the serial number.
std::string expandExchange(const std::string& tmpl, int serial);

// The prefix of a callsign as CQ WPX counts it: N8BJQ -> N8, HG25ABC -> HG25, RAEM -> RA0,
// LX/DL1ABC -> LX0, WN5N/7 -> WN7, DL1ABC/P -> DL1. Empty for an empty call.
std::string wpxPrefix(const std::string& call);

}  // namespace gtty
