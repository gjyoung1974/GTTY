// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/log/cabrillo.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>

namespace gtty {

namespace {

std::string upperOf(const std::string& s) {
  std::string out = s;
  for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

// One line of a header value: no line breaks, no space at either end.
std::string oneLine(const std::string& s) {
  std::string out;
  for (char c : s) out += (c == '\r' || c == '\n' || c == '\t') ? ' ' : c;
  size_t a = out.find_first_not_of(' ');
  if (a == std::string::npos) return "";
  return out.substr(a, out.find_last_not_of(' ') - a + 1);
}

std::string padded(const std::string& s, size_t width) {
  return s.size() >= width ? s : s + std::string(width - s.size(), ' ');
}

int bandBottomKhz(const std::string& band) {
  struct B { const char* name; int khz; };
  static const B bands[] = {{"160m", 1800}, {"80m", 3500}, {"60m", 5250}, {"40m", 7000}, {"30m", 10100},
                            {"20m", 14000}, {"17m", 18068}, {"15m", 21000}, {"12m", 24890}, {"10m", 28000},
                            {"6m", 50}, {"2m", 144}, {"70cm", 432}};
  for (const B& b : bands) if (band == b.name) return b.khz;
  return 0;
}

}  // namespace

const char* cabrilloMode(const std::string& mode) {
  const std::string m = upperOf(mode);
  return m == "RTTY" ? "RY" : m == "CW" ? "CW" : "DG";
}

int cabrilloKhz(const Qso& q) {
  if (q.freqHz > 0) {
    const double khz = q.freqHz / 1000.0;
    // Above 30 MHz Cabrillo names the band, not the frequency: 50, 144, 432.
    if (khz >= 30000) return bandBottomKhz(q.band);
    return static_cast<int>(std::floor(khz));
  }
  return bandBottomKhz(q.band);
}

std::string cabrilloQsoLine(const Qso& q, const std::string& myCall, int transmitter) {
  // timeUtc is "YYYY-MM-DD HH:MM:SS".
  const std::string date = q.timeUtc.size() >= 10 ? q.timeUtc.substr(0, 10) : "0000-00-00";
  const std::string time = q.timeUtc.size() >= 16 ? q.timeUtc.substr(11, 2) + q.timeUtc.substr(14, 2) : "0000";
  char head[64];
  std::snprintf(head, sizeof head, "QSO: %5d %s %s %s ", cabrilloKhz(q), cabrilloMode(q.mode), date.c_str(), time.c_str());
  std::string line = head;
  line += padded(upperOf(oneLine(myCall)), 13) + ' ' + padded(oneLine(q.rstSent), 3) + ' ' + padded(upperOf(oneLine(q.exchSent)), 6) + ' ';
  line += padded(upperOf(oneLine(q.call)), 13) + ' ' + padded(oneLine(q.rstRcvd), 3) + ' ' + padded(upperOf(oneLine(q.exchRcvd)), 6);
  if (transmitter >= 0) line += ' ' + std::to_string(transmitter);
  else line.erase(line.find_last_not_of(' ') + 1);
  return line;
}

std::string cabrilloLog(const CabrilloHeader& h, const std::vector<Qso>& qsos) {
  std::string out;
  auto tag = [&](const char* name, const std::string& value, bool always = false) {
    const std::string v = oneLine(value);
    if (v.empty() && !always) return;
    out += name;
    out += ':';
    if (!v.empty()) out += ' ' + v;
    out += "\r\n";
  };
  // RTTY alone is RTTY and CW alone is CW; anything else gtty sends is a digital mode,
  // and CW among the others makes the log a mixed one.
  bool allRtty = true, allCw = !qsos.empty(), anyCw = false;
  for (const Qso& q : qsos) {
    if (upperOf(q.mode) != "RTTY") allRtty = false;
    if (upperOf(q.mode) == "CW") anyCw = true; else allCw = false;
  }
  const bool multiOp = upperOf(oneLine(h.categoryOperator)) == "MULTI-OP";

  tag("START-OF-LOG", "3.0");
  tag("CONTEST", upperOf(h.contest), true);
  tag("CALLSIGN", upperOf(h.callsign), true);
  tag("LOCATION", upperOf(h.location));
  tag("CATEGORY-OPERATOR", upperOf(h.categoryOperator));
  tag("CATEGORY-ASSISTED", upperOf(h.categoryAssisted));
  tag("CATEGORY-BAND", upperOf(h.categoryBand));
  tag("CATEGORY-MODE", allCw ? "CW" : anyCw ? "MIXED" : allRtty ? "RTTY" : "DIGI");
  tag("CATEGORY-POWER", upperOf(h.categoryPower));
  tag("CATEGORY-STATION", upperOf(h.categoryStation));
  tag("CATEGORY-TRANSMITTER", upperOf(h.categoryTransmitter));
  tag("CATEGORY-OVERLAY", upperOf(h.categoryOverlay));
  tag("CLAIMED-SCORE", h.claimedScore);
  tag("CLUB", h.club);
  tag("CREATED-BY", h.createdBy);
  tag("EMAIL", h.email);
  tag("GRID-LOCATOR", h.gridLocator);
  tag("NAME", h.name);
  size_t lines = 0;
  for (const std::string& a : h.address)
    if (!oneLine(a).empty() && lines++ < 6) tag("ADDRESS", a);
  tag("OPERATORS", upperOf(h.operators));
  for (const std::string& s : h.soapbox) tag("SOAPBOX", s);
  for (const Qso& q : qsos) out += cabrilloQsoLine(q, h.callsign, multiOp ? 0 : -1) + "\r\n";
  out += "END-OF-LOG:\r\n";
  return out;
}

bool writeCabrillo(const std::string& path, const CabrilloHeader& h, const std::vector<Qso>& qsos, std::string& err) {
  std::ofstream f(path, std::ios::binary);
  if (!f) { err = "cannot write " + path; return false; }
  f << cabrilloLog(h, qsos);
  f.flush();
  if (!f) { err = "cannot write " + path; return false; }
  return true;
}

}  // namespace gtty
