// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/baudot.h"

#include <cctype>

namespace gtty {

namespace {
// Index = 5-bit code. Control codes are represented with:
//   '\0' blank, '\n' LF, '\r' CR, '\x1b' FIGS, '\x1f' LTRS, '\a' BELL, '\x05' ENQ(WRU)
const char kLetters[33] = {
    '\0', 'E', '\n', 'A', ' ', 'S', 'I', 'U', '\r', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
    'T',  'Z', 'L',  'W', 'H', 'Y', 'P', 'Q', 'O',  'B', 'G', '\x1b', 'M', 'X', 'V', '\x1f', 0};

const char kFiguresITA2[33] = {
    '\0', '3', '\n', '-', ' ', '\'', '8', '7', '\r', '\x05', '4', '\a', ',', '!', ':', '(',
    '5',  '+', ')',  '2', '#', '6',  '0', '1', '9',  '?',    '&', '\x1b', '.', '/', '=', '\x1f', 0};

const char kFiguresUSTTY[33] = {
    '\0', '3', '\n', '-', ' ', '\a', '8', '7', '\r', '$', '4', '\'', ',', '!', ':', '(',
    '5',  '"', ')',  '2', '#', '6',  '0', '1', '9',  '?', '&', '\x1b', '.', '/', ';', '\x1f', 0};
}  // namespace

namespace baudot {
const char* lettersTable() { return kLetters; }
const char* figuresTable(BaudotVariant v) {
  return v == BaudotVariant::ITA2 ? kFiguresITA2 : kFiguresUSTTY;
}

std::string otherShiftReading(const std::string& word, BaudotVariant v, bool* toFigures) {
  if (word.size() < 2 || (word.front() == '[' && word.back() == ']')) return {};
  const char* letters = lettersTable();
  const char* figures = figuresTable(v);
  auto codeOf = [](const char* table, char c) {
    for (int code = 0; code < 32; ++code)
      if (table[code] == c) return code;
    return -1;
  };
  auto printable = [](char c) { return c > ' ' && c < 0x7f; };

  bool allTopRow = true, anyPunct = false;
  for (char raw : word) {
    char c = static_cast<char>(std::toupper(static_cast<unsigned char>(raw)));
    int code = std::isalpha(static_cast<unsigned char>(c)) ? codeOf(letters, c) : -1;
    if (code < 0 || !std::isdigit(static_cast<unsigned char>(figures[code]))) allTopRow = false;
    if (std::ispunct(static_cast<unsigned char>(c))) anyPunct = true;
  }
  std::string out;
  if (allTopRow) {
    for (char raw : word)
      out.push_back(figures[codeOf(letters, static_cast<char>(std::toupper(static_cast<unsigned char>(raw))))]);
    if (toFigures) *toFigures = true;
    return out;
  }
  if (!anyPunct) return {};
  bool changed = false;
  for (char raw : word) {
    char c = static_cast<char>(std::toupper(static_cast<unsigned char>(raw)));
    if (std::ispunct(static_cast<unsigned char>(c))) {
      int code = codeOf(figures, c);
      if (code < 0 || !printable(letters[code])) return {};   // not a character this alphabet prints
      out.push_back(letters[code]);
      changed = true;
    } else {
      out.push_back(c);
    }
  }
  if (!changed) return {};
  if (toFigures) *toFigures = false;
  return out;
}
}  // namespace baudot

std::vector<uint8_t> BaudotEncoder::encode(char c) {
  std::vector<uint8_t> out;
  if (c == '\n') {
    out.push_back(baudot::CR);
    out.push_back(baudot::LF);
    return out;
  }
  if (c == '\r') return out;  // '\n' already produces CR LF
  c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

  // Shift-agnostic codes first.
  if (c == ' ') {
    out.push_back(baudot::SPACE);
    if (uos_ && shift_ == Shift::Figures) shift_ = Shift::Letters;
    return out;
  }

  const char* figs = baudot::figuresTable(variant_);
  for (int i = 0; i < 32; ++i) {
    if (kLetters[i] == c && i != 0 && i != 0x1b && i != 0x1f) {
      if (shift_ != Shift::Letters) { out.push_back(baudot::LTRS); shift_ = Shift::Letters; }
      out.push_back(static_cast<uint8_t>(i));
      return out;
    }
  }
  for (int i = 0; i < 32; ++i) {
    if (figs[i] == c && i != 0 && i != 0x1b && i != 0x1f && i != 2 && i != 4 && i != 8) {
      if (shift_ != Shift::Figures) { out.push_back(baudot::FIGS); shift_ = Shift::Figures; }
      out.push_back(static_cast<uint8_t>(i));
      return out;
    }
  }
  return out;  // unsupported character
}

std::vector<uint8_t> BaudotEncoder::encode(const std::string& s) {
  std::vector<uint8_t> out;
  for (char c : s) {
    auto codes = encode(c);
    out.insert(out.end(), codes.begin(), codes.end());
  }
  return out;
}

std::optional<char> BaudotDecoder::decode(uint8_t code) {
  code &= 0x1f;
  switch (code) {
    case baudot::LTRS: figures_ = false; return std::nullopt;
    case baudot::FIGS: figures_ = true; return std::nullopt;
    case baudot::BLANK: return std::nullopt;
    case baudot::SPACE:
      if (uos_) figures_ = false;
      return ' ';
    default: break;
  }
  const char* table = figures_ ? baudot::figuresTable(variant_) : kLetters;
  char c = table[code];
  // BELL and WRU are functions of a teleprinter, not characters: nothing to print. Noise
  // decodes to them as often as to any figure, and a BEL in the text shows as a box in the
  // receive panes and rings the terminal of a logger that reads it over XML-RPC.
  if (c == '\0' || c == '\x05' || c == '\a') return std::nullopt;
  return c;
}

}  // namespace gtty
