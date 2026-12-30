// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#pragma once

#include <cstdint>
#include <deque>
#include <string>

namespace gtty {

// A non-destructive, bounded event stream: every client maintains its own cursor.
class ContestClicks {
 public:
  ContestClicks();
  void append(const std::string& kind, const std::string& word);
  std::string read(const std::string& cursor) const;

 private:
  struct Event { uint64_t id; std::string kind, word; };
  std::string session_;
  uint64_t last_ = 0;
  std::deque<Event> events_;
};

// Returns "call", "exchange", or empty for a word that is neither.
std::string classifyContestClick(const std::string& preceding, const std::string& word);

struct ContestClick { std::string kind, word; };
ContestClick contestClickAt(const std::string& preceding, const std::string& token, size_t offset);

}  // namespace gtty
