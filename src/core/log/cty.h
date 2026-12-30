// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The country file (cty.dat, by AD1C, from country-files.com): which DXCC entity, continent
// and zones a callsign belongs to. Contest scoring goes by it, and so does everything
// that says where a station is.
//
// The file is a list of entities. Each starts with a line of eight fields ended by colons:
//   name: CQ zone: ITU zone: continent: latitude: longitude (west positive): UTC offset: primary prefix:
// followed by its prefixes and callsigns, separated by commas and ended by a semicolon.
// One that starts with '=' is a whole callsign, any other a prefix. Either may carry
// what differs from the entity: (CQ zone) [ITU zone] <lat/long> {continent} ~UTC offset~.
// A primary prefix that starts with '*' marks an entity of the WAE list that is not on the
// DXCC list (Sicily, Shetland, European Turkey): CQ's contests count those, ARRL's do not.
#pragma once
#include <string>
#include <unordered_map>
#include <vector>

namespace gtty {

struct CountryInfo {
  bool found = false;
  bool maritime = false;   // /MM or /AM: on no land, so in no country
  std::string name;        // "Fed. Rep. of Germany"
  std::string prefix;      // the entity's primary prefix: "DL"
  std::string continent;   // NA SA EU AF AS OC
  int cqZone = 0, ituZone = 0;
};

class CountryFile {
 public:
  bool load(const std::string& path, std::string& err);
  // The same from text already in hand; replaces what was loaded. False when it holds no entity.
  bool parse(const std::string& text);
  bool loaded() const { return !entities_.empty(); }
  size_t size() const { return entities_.size(); }   // entities, the WAE ones included

  // Where a callsign is. `wae` false leaves the WAE-only entities out, so that their
  // stations fall to the DXCC entity they are in (IT9 to Italy).
  CountryInfo lookup(const std::string& call, bool wae = true) const;

 private:
  struct Entity {
    std::string name, prefix, continent;
    int cqZone = 0, ituZone = 0;
    bool waeOnly = false;
  };
  struct Alias {
    int entity = 0;
    int cqZone = 0, ituZone = 0;   // 0: the entity's
    std::string continent;         // blank: the entity's
  };
  const Alias* find(const std::unordered_map<std::string, std::vector<Alias>>& in, const std::string& key, bool wae) const;
  CountryInfo info(const Alias& a) const;

  std::vector<Entity> entities_;
  std::unordered_map<std::string, std::vector<Alias>> exact_, prefixes_;
  size_t longest_ = 0;   // the longest prefix
};

}  // namespace gtty
