// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/log/cty.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace gtty {

namespace {

std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::string upperOf(const std::string& s) {
  std::string out = s;
  for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

bool isDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

// What follows a stroke without saying where the station is.
bool isDesignator(const std::string& part) {
  static const char* const kNames[] = {"P", "M", "A", "E", "J", "QRP", "LH", "R", "B", "QRPP"};
  for (const char* n : kNames) if (part == n) return true;
  return false;
}

}  // namespace

bool CountryFile::load(const std::string& path, std::string& err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) { err = "cannot read " + path; return false; }
  std::stringstream ss;
  ss << f.rdbuf();
  if (!parse(ss.str())) { err = path + " is not a country file (cty.dat)"; return false; }
  return true;
}

bool CountryFile::parse(const std::string& text) {
  entities_.clear();
  exact_.clear();
  prefixes_.clear();
  longest_ = 0;
  size_t pos = 0;
  while (pos < text.size()) {
    // The eight fields of the entity, each ended by a colon.
    std::string field[8];
    bool whole = true;
    for (int i = 0; i < 8; ++i) {
      size_t colon = text.find(':', pos);
      if (colon == std::string::npos) { whole = false; break; }
      field[i] = trim(text.substr(pos, colon - pos));
      pos = colon + 1;
    }
    if (!whole) break;
    size_t end = text.find(';', pos);
    if (end == std::string::npos) end = text.size();
    const std::string aliases = text.substr(pos, end - pos);
    pos = end + 1;

    Entity e;
    e.name = field[0];
    e.cqZone = std::atoi(field[1].c_str());
    e.ituZone = std::atoi(field[2].c_str());
    e.continent = upperOf(field[3]);
    e.prefix = upperOf(field[7]);
    if (!e.prefix.empty() && e.prefix[0] == '*') { e.waeOnly = true; e.prefix.erase(0, 1); }
    if (e.name.empty() || e.prefix.empty() || e.continent.size() != 2) continue;   // not an entity: skip it
    const int index = static_cast<int>(entities_.size());
    entities_.push_back(e);

    size_t a = 0;
    while (a <= aliases.size()) {
      size_t comma = aliases.find(',', a);
      if (comma == std::string::npos) comma = aliases.size();
      std::string tok = trim(aliases.substr(a, comma - a));
      a = comma + 1;
      if (tok.empty()) continue;
      const bool whole_call = tok[0] == '=';
      if (whole_call) tok.erase(0, 1);
      Alias al;
      al.entity = index;
      const size_t mark = tok.find_first_of("([<{~");
      std::string key = upperOf(tok.substr(0, mark));
      // The overrides, in any order.
      for (size_t i = mark; i != std::string::npos && i < tok.size();) {
        const char open = tok[i];
        const char close = open == '(' ? ')' : open == '[' ? ']' : open == '<' ? '>' : open == '{' ? '}' : '~';
        size_t j = tok.find(close, i + 1);
        if (j == std::string::npos) break;
        const std::string v = tok.substr(i + 1, j - i - 1);
        if (open == '(') al.cqZone = std::atoi(v.c_str());
        else if (open == '[') al.ituZone = std::atoi(v.c_str());
        else if (open == '{') al.continent = upperOf(v);
        i = j + 1;
      }
      if (key.empty()) continue;
      (whole_call ? exact_ : prefixes_)[key].push_back(al);
      if (!whole_call && key.size() > longest_) longest_ = key.size();
    }
  }
  return !entities_.empty();
}

const CountryFile::Alias* CountryFile::find(const std::unordered_map<std::string, std::vector<Alias>>& in,
                                            const std::string& key, bool wae) const {
  auto it = in.find(key);
  if (it == in.end()) return nullptr;
  // With the WAE list its entity comes first; without it, it does not count.
  const Alias* other = nullptr;
  for (const Alias& a : it->second) {
    const bool waeOnly = entities_[static_cast<size_t>(a.entity)].waeOnly;
    if (waeOnly && wae) return &a;
    if (!waeOnly && !other) other = &a;
  }
  return other;
}

CountryInfo CountryFile::info(const Alias& a) const {
  const Entity& e = entities_[static_cast<size_t>(a.entity)];
  CountryInfo c;
  c.found = true;
  c.name = e.name;
  c.prefix = e.prefix;
  c.continent = a.continent.empty() ? e.continent : a.continent;
  c.cqZone = a.cqZone ? a.cqZone : e.cqZone;
  c.ituZone = a.ituZone ? a.ituZone : e.ituZone;
  return c;
}

CountryInfo CountryFile::lookup(const std::string& callIn, bool wae) const {
  CountryInfo none;
  const std::string call = upperOf(trim(callIn));
  if (call.empty() || entities_.empty()) return none;
  // A callsign the file names whole, strokes and all.
  if (const Alias* a = find(exact_, call, wae)) return info(*a);

  std::vector<std::string> parts;
  size_t start = 0;
  while (true) {
    size_t slash = call.find('/', start);
    std::string p = call.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    if (!p.empty()) parts.push_back(p);
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  if (parts.empty()) return none;
  // The home call is the longest part. Of the others, the first that says where the
  // station is decides: a prefix (KH6/W1AW, W1AW/KH6) or a call area (W1AW/4).
  size_t home = 0;
  for (size_t i = 1; i < parts.size(); ++i) if (parts[i].size() > parts[home].size()) home = i;
  std::string key = parts[home];
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i == home) continue;
    const std::string& p = parts[i];
    if (i > home && (p == "MM" || p == "AM")) { none.maritime = true; return none; }
    if (i > home && isDesignator(p)) continue;
    if (p.size() == 1 && isDigit(p[0])) {
      // The call area takes the place of the first digit of the home call.
      for (char& c : key) if (isDigit(c)) { c = p[0]; break; }
      break;
    }
    key = p;
    break;
  }
  if (key != call)
    if (const Alias* a = find(exact_, key, wae)) return info(*a);
  for (size_t n = std::min(key.size(), longest_); n >= 1; --n)
    if (const Alias* a = find(prefixes_, key.substr(0, n), wae)) return info(*a);
  return none;
}

}  // namespace gtty
