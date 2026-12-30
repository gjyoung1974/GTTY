// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/rig/tinyfsk_keyer.h"

namespace gtty {

TinyFskKeyer::~TinyFskKeyer() { close(); }

bool TinyFskKeyer::open(const std::string&, const RttyParams&, bool, std::string& err) {
  err = "TinyFSK is not yet supported on Windows";
  return false;
}

void TinyFskKeyer::close() {}

void TinyFskKeyer::wake() {}

}  // namespace gtty
