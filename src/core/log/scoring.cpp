// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/log/scoring.h"

#include <cctype>
#include <cstdlib>
#include <set>

#include "core/log/contest.h"

namespace gtty {

namespace {

std::string upperOf(const std::string& s) {
  std::string out = s;
  for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> v;
  std::string cur;
  for (char c : s) {
    if (c == ' ' || c == '\t') { if (!cur.empty()) { v.push_back(cur); cur.clear(); } }
    else cur += c;
  }
  if (!cur.empty()) v.push_back(cur);
  return v;
}

bool allDigits(const std::string& s) {
  if (s.empty()) return false;
  for (char c : s) if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  return true;
}

// 80, 40, 20, 15 and 10 m; low: the two where CQ WPX doubles the points.
bool contestBand(const std::string& band, bool* low = nullptr) {
  const std::string b = upperOf(band);
  if (low) *low = b == "80M" || b == "40M";
  return b == "80M" || b == "40M" || b == "20M" || b == "15M" || b == "10M";
}

// The USA and Canada as the country file names them: W/VE stations send a state or
// province, and neither is a country multiplier in the Roundup.
bool isWve(const CountryInfo& c) { return c.found && (c.prefix == "K" || c.prefix == "VE"); }

// The first part of the received exchange that is not a number: the state, province or DX.
std::string placeOf(const std::vector<std::string>& rcvd) {
  for (const std::string& w : rcvd) if (!allDigits(w)) return w;
  return "";
}

// 1, 2 or 3: the same country, the same continent, another continent.
int distance(const CountryInfo& me, const CountryInfo& other) {
  if (other.prefix == me.prefix) return 1;
  return other.continent == me.continent ? 2 : 3;
}

}  // namespace

std::string contestQth(const std::string& token) {
  static const char* const kPlaces[] = {
      "AL", "AZ", "AR", "CA", "CO", "CT", "DE", "FL", "GA", "ID", "IL", "IN", "IA", "KS", "KY", "LA", "ME", "MD",
      "MA", "MI", "MN", "MS", "MO", "MT", "NE", "NV", "NH", "NJ", "NM", "NY", "NC", "ND", "OH", "OK", "OR", "PA",
      "RI", "SC", "SD", "TN", "TX", "UT", "VT", "VA", "WA", "WV", "WI", "WY", "DC",
      "NB", "NS", "QC", "ON", "MB", "SK", "AB", "BC", "NT", "NL", "LB", "NU", "YT", "PE"};
  static const char* const kAlias[][2] = {{"NWT", "NT"}, {"NF", "NL"}, {"NFLD", "NL"}, {"PEI", "PE"}, {"PQ", "QC"},
                                          {"LAB", "LB"}};
  std::string t = upperOf(token);
  for (const auto& a : kAlias) if (t == a[0]) t = a[1];
  for (const char* p : kPlaces) if (t == p) return t;
  return "";
}

ContestScore scoreContest(const std::string& contest, const std::string& myCall, const std::vector<Qso>& qsos,
                          const CountryFile& cty) {
  ContestScore s;
  s.perQso.resize(qsos.size());
  const ContestDef* def = findContest(contest);
  if (!def || def->scoring == ContestScoring::None || !cty.loaded()) return s;
  const ContestScoring kind = def->scoring;
  // CQ's contests go by the WAE list as well as the DXCC list; ARRL's by the DXCC list.
  const bool wae = kind != ContestScoring::ArrlRttyRoundup;
  const CountryInfo me = cty.lookup(myCall, wae);
  if (!me.found) return s;
  s.scored = true;
  switch (kind) {
    case ContestScoring::CqWwRtty: s.multNames[0] = "countries"; s.multNames[1] = "zones"; s.multNames[2] = "states"; break;
    case ContestScoring::CqWpxRtty: s.multNames[0] = "prefixes"; break;
    case ContestScoring::ArrlRttyRoundup: s.multNames[0] = "states"; s.multNames[1] = "countries"; break;
    case ContestScoring::None: break;
  }

  std::set<std::string> worked;       // call and band
  std::set<std::string> seen[3];      // multipliers had, by kind
  auto mult = [&](QsoScore& q, int kindOfMult, const std::string& key) {
    if (key.empty() || !seen[kindOfMult].insert(key).second) return;
    q.mult[kindOfMult] = true;
    ++s.mults[kindOfMult];
  };

  for (size_t i = 0; i < qsos.size(); ++i) {
    const Qso& q = qsos[i];
    QsoScore& r = s.perQso[i];
    const std::string call = upperOf(q.call);
    const std::string band = upperOf(q.band);
    r.country = cty.lookup(call, wae);
    bool low = false;
    if (call.empty() || !contestBand(band, &low)) continue;
    if (!worked.insert(call + '|' + band).second) { r.dupe = true; ++s.dupes; continue; }
    r.counted = true;
    ++s.qsos;
    const std::vector<std::string> rcvd = words(upperOf(q.exchRcvd));
    const CountryInfo& c = r.country;

    switch (kind) {
      case ContestScoring::CqWwRtty: {
        // The zone as received; as the country file has it when none was typed.
        int zone = 0;
        if (!rcvd.empty() && allDigits(rcvd[0]) && rcvd[0].size() <= 2) zone = std::atoi(rcvd[0].c_str());
        if (zone < 1 || zone > 40) zone = c.cqZone;
        r.zone = zone;
        if (zone >= 1 && zone <= 40) mult(r, 1, band + '|' + std::to_string(zone));
        if (!c.found) break;                       // at sea, or in no country: the zone alone
        r.points = distance(me, c);
        mult(r, 0, band + '|' + c.prefix);
        if (isWve(c)) {
          const std::string place = contestQth(placeOf(rcvd));
          if (!place.empty()) mult(r, 2, band + '|' + place);
        }
        break;
      }
      case ContestScoring::CqWpxRtty: {
        if (!c.found) break;
        r.points = distance(me, c) * (low ? 2 : 1);
        mult(r, 0, wpxPrefix(call));
        break;
      }
      case ContestScoring::ArrlRttyRoundup: {
        r.points = 1;
        if (!c.found) break;                       // at sea: for the QSO only
        if (isWve(c)) mult(r, 0, contestQth(placeOf(rcvd)));
        else mult(r, 1, c.prefix);
        break;
      }
      case ContestScoring::None: break;
    }
    s.points += r.points;
  }
  return s;
}

}  // namespace gtty
