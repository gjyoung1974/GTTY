// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The claimed score of a contest log, by the sponsors' rules as read in December 2026:
//
//   CQ WW RTTY         1 point for the same country, 2 for another country on the same
//                      continent, 3 for another continent. Multipliers on each band:
//                      countries (DXCC and WAE), CQ zones, and the 48 states, DC and 14
//                      Canadian call areas. Score: points x multipliers.
//   CQ WPX RTTY        The same three cases are worth 1, 2 and 3 points on 20, 15 and 10 m
//                      and twice that on 40 and 80 m. Multipliers: prefixes, once each.
//   ARRL RTTY Roundup  1 point a QSO. Multipliers, once each: the 48 states and DC,
//                      Canadian provinces and territories with Labrador, and DXCC
//                      entities but for the USA and Canada (Hawaii and Alaska are entities).
//
// All three: 80, 40, 20, 15 and 10 m, a station once a band, a dupe worth nothing.
// The score is what the log claims; the sponsor's checking decides what it is worth.
#pragma once
#include <string>
#include <vector>

#include "core/log/cty.h"
#include "core/log/logbook.h"

namespace gtty {

struct QsoScore {
  int points = 0;
  bool dupe = false;
  bool counted = false;    // on a contest band and not a dupe
  bool mult[3] = {};       // a new multiplier of kind 0, 1 or 2 (see ContestScore::multNames)
  CountryInfo country;     // where the station is, by the list the contest goes by
  int zone = 0;            // CQ WW: the zone it counts for
};

struct ContestScore {
  bool scored = false;     // false: this contest is not scored, or there is no country file, or it does not know my call
  int qsos = 0;            // QSOs that count
  int dupes = 0;
  int points = 0;
  int mults[3] = {};
  const char* multNames[3] = {"", "", ""};   // "countries", "zones", "states"; "" for a kind the contest has not
  int multTotal() const { return mults[0] + mults[1] + mults[2]; }
  long long total() const { return static_cast<long long>(points) * multTotal(); }
  std::vector<QsoScore> perQso;   // one for each QSO given, in that order
};

// The QSOs in the order made (Logbook::forContest gives them so). A contest gtty does
// not know, an empty country file or a callsign of mine that is in no country: not scored.
ContestScore scoreContest(const std::string& contest, const std::string& myCall, const std::vector<Qso>& qsos,
                          const CountryFile& cty);

// A state, DC or Canadian province, territory or call area as the sponsors abbreviate it
// (NWT -> NT, PEI -> PE, NF -> NL); "" for anything else, Hawaii and Alaska among it.
std::string contestQth(const std::string& token);

}  // namespace gtty
