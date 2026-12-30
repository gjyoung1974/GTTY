// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/log/contest.h"

#include <cctype>
#include <cstdio>

namespace gtty {

namespace {

std::string upperOf(const std::string& s) {
  std::string out = s;
  for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

bool isDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

bool hasDigit(const std::string& s) {
  for (char c : s) if (isDigit(c)) return true;
  return false;
}

// A call without a stroke: everything up to its last digit. Without a digit, the first
// two letters and a zero.
std::string plainPrefix(const std::string& call) {
  size_t last = std::string::npos;
  for (size_t i = 0; i < call.size(); ++i) if (isDigit(call[i])) last = i;
  if (last == std::string::npos) return call.substr(0, 2) + "0";
  return call.substr(0, last + 1);
}

// What follows a stroke without saying where the station is.
bool isDesignator(const std::string& part) {
  static const char* const kNames[] = {"P", "M", "MM", "AM", "A", "E", "J", "QRP", "LH", "R", "B"};
  for (const char* n : kNames) if (part == n) return true;
  return false;
}

}  // namespace

const std::vector<ContestDef>& contests() {
  static const std::vector<ContestDef> list = {
      {"CQ-WW-RTTY", "CQ WW RTTY", "CQWWRTTY", "05 CA",
       "CQ zone, then the state or province (W and VE) or DX: 05 CA, 14 DX", ContestScoring::CqWwRtty},
      {"CQ-WPX-RTTY", "CQ WPX RTTY", "CQWPXRTTY", "#", "Serial number: #", ContestScoring::CqWpxRtty},
      {"ARRL-RTTY", "ARRL RTTY Roundup", "ARRLRTTY", "CA",
       "State or province (W and VE), or the serial number (DX): CA, or #", ContestScoring::ArrlRttyRoundup},
  };
  return list;
}

const ContestDef* findContest(const std::string& id) {
  const std::string want = upperOf(id);
  for (const ContestDef& c : contests())
    if (want == c.id) return &c;
  return nullptr;
}

std::string n1mmContestName(const std::string& id) {
  if (id.empty()) return "DX";
  if (const ContestDef* c = findContest(id)) return c->n1mmName;
  return upperOf(id);
}

std::string expandExchange(const std::string& tmpl, int serial) {
  char num[16];
  std::snprintf(num, sizeof num, "%03d", serial);
  size_t a = tmpl.find_first_not_of(" \t");
  if (a == std::string::npos) return num;
  size_t b = tmpl.find_last_not_of(" \t");
  std::string out;
  for (size_t i = a; i <= b; ++i) {
    if (tmpl[i] == '#') out += num;
    else out += static_cast<char>(std::toupper(static_cast<unsigned char>(tmpl[i])));
  }
  return out;
}

std::string wpxPrefix(const std::string& callIn) {
  const std::string call = upperOf(callIn);
  if (call.empty()) return "";
  std::vector<std::string> parts;
  size_t start = 0;
  while (true) {
    size_t slash = call.find('/', start);
    std::string p = call.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    if (!p.empty()) parts.push_back(p);
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  if (parts.empty()) return "";
  // The home call is the longest part; of the others, the first that says where the
  // station is decides the prefix.
  size_t home = 0;
  for (size_t i = 1; i < parts.size(); ++i) if (parts[i].size() > parts[home].size()) home = i;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i == home) continue;
    const std::string& p = parts[i];
    if (i > home && isDesignator(p)) continue;
    if (p.size() == 1 && isDigit(p[0])) {
      // A call area: it takes the place of the last digit of the home prefix.
      std::string prefix = plainPrefix(parts[home]);
      if (hasDigit(parts[home])) prefix.back() = p[0];
      else prefix = parts[home].substr(0, 2) + p;
      return prefix;
    }
    return hasDigit(p) ? p : p + "0";
  }
  return plainPrefix(parts[home]);
}

}  // namespace gtty
