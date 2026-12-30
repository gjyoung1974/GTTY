// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// SerialPtt on Windows: see serial_ptt.cpp for the other systems, and serial_win.h for
// how a port is shared with the FSK keyer.
#include "core/rig/serial_ptt.h"

#include "core/rig/serial_win.h"

namespace gtty {

SerialPtt::~SerialPtt() { close(); }

bool SerialPtt::open(const std::string& device, Line line, std::string& err) {
  close();
  // Opening lets go of DTR and RTS, unless the port is already open here for the
  // keyer, whose line is then left alone.
  int id = winserial::open(device, err);
  if (id < 0) return false;
  fd_ = id;
  bit_ = line == Line::Rts ? 1 : 0;
  device_ = device;
  return true;
}

void SerialPtt::close() {
  if (fd_ < 0) return;
  set(false);
  winserial::close(fd_);
  fd_ = -1;
  device_.clear();
}

bool SerialPtt::set(bool on, std::string* err) {
  if (fd_ < 0) { if (err) *err = "PTT port not open"; return false; }
  if (!winserial::setLine(fd_, bit_ == 1, on)) {
    if (err) *err = device_ + ": " + winserial::lastError();
    return false;
  }
  return true;
}

bool SerialPtt::get() const { return fd_ >= 0 && winserial::getLine(fd_, bit_ == 1); }

}  // namespace gtty
