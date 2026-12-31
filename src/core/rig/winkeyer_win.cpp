// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/rig/winkeyer.h"

namespace gtty {

WinKeyer::~WinKeyer() { close(); }

bool WinKeyer::open(const std::string&, std::string& err) {
  err = "WinKeyer is not yet supported on Windows";
  return false;
}

void WinKeyer::close() {}
void WinKeyer::wake() {}
void WinKeyer::setSpeed(int) {}
bool WinKeyer::sendText(const std::string&) { return false; }
void WinKeyer::clear() {}
void WinKeyer::tune(bool) {}

}  // namespace gtty
