// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/net/contest_clicks.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <chrono>
#include <random>
#include <sstream>

#include "core/log/callsign.h"

namespace gtty {
namespace {
std::string upper(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

bool validWord(const std::string& word) {
  return !word.empty() && word.size() <= 32 &&
      std::all_of(word.begin(), word.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '/';
      });
}

bool endsExchange(const std::string& word) {
  return word == "DE" || word == "TU" || word == "CQ" || word == "QRZ"
      || word == "K" || word == "SK" || word == "QSL";
}

// A word that is not an exchange when clicked. DE and SK end an exchange that came
// before them, but clicked they are one: Delaware and Saskatchewan.
bool notAnExchange(const std::string& word) {
  return endsExchange(word) && word != "DE" && word != "SK";
}
}  // namespace

ContestClicks::ContestClicks() {
  std::random_device random;
  std::ostringstream s;
  s << std::hex << std::chrono::steady_clock::now().time_since_epoch().count()
    << random() << random();
  session_ = s.str();
}

void ContestClicks::append(const std::string& kind, const std::string& word) {
  if ((kind != "call" && kind != "exchange") || !validWord(word)) return;
  events_.push_back({++last_, kind, upper(word)});
  if (events_.size() > 256) events_.pop_front();
}

std::string ContestClicks::read(const std::string& cursor) const {
  std::string status = "ok";
  uint64_t since = 0;
  const auto separator = cursor.find(':');
  if (cursor.empty()) {
    status = "initial";
  } else if (separator == std::string::npos || cursor.substr(0, separator) != session_) {
    status = "reset";
  } else {
    const char* first = cursor.data() + separator + 1;
    const char* end = cursor.data() + cursor.size();
    const auto parsed = std::from_chars(first, end, since);
    if (parsed.ec != std::errc{} || parsed.ptr != end || since > last_) status = "reset";
    else if (!events_.empty() && since < events_.front().id - 1) status = "overflow";
  }
  std::string result = "v1|" + session_ + "|" + std::to_string(last_) + "|" + status;
  if (status == "ok") {
    for (const Event& e : events_)
      if (e.id > since)
        result += "\n" + std::to_string(e.id) + "|" + e.kind + "|" + e.word;
  }
  return result;
}

std::string classifyContestClick(const std::string& preceding, const std::string& wordIn) {
  const std::string word = upper(wordIn);
  if (!validWord(word) || word == "599" || word == "5NN") return {};
  const std::string text = upper(preceding);
  std::string token;
  bool afterReport = false;
  int exchangeWords = 0;
  for (size_t i = 0; i <= text.size(); ++i) {
    const unsigned char c = i < text.size() ? static_cast<unsigned char>(text[i]) : ' ';
    if (std::isalnum(c) || c == '/') {
      token.push_back(static_cast<char>(c));
      continue;
    }
    if (token.empty()) continue;
    if (token == "599" || token == "5NN") {
      afterReport = true;
      exchangeWords = 0;
    } else if (afterReport) {
      if (endsExchange(token)) afterReport = false;
      else ++exchangeWords;
    }
    token.clear();
  }
  if (afterReport && exchangeWords < 3 && !notAnExchange(word)) return "exchange";
  if (looksLikeCallsign(word)) return "call";
  return {};
}

ContestClick contestClickAt(const std::string& preceding, const std::string& token, size_t offset) {
  size_t first = 0, last = token.size();
  auto wordChar = [](unsigned char c) { return std::isalnum(c) || c == '/'; };
  while (first < last && !wordChar(static_cast<unsigned char>(token[first]))) ++first;
  while (last > first && !wordChar(static_cast<unsigned char>(token[last - 1]))) --last;
  if (offset < first || offset >= last) return {};
  std::string word = upper(token.substr(first, last - first));
  std::string context = preceding;
  if (word.size() > 3 && (word.compare(0, 3, "599") == 0 || word.compare(0, 3, "5NN") == 0)) {
    if (offset - first < 3) return {};
    context += " " + word.substr(0, 3) + " ";
    word.erase(0, 3);
  }
  return {classifyContestClick(context, word), word};
}

}  // namespace gtty
