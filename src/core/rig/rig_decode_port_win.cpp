// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// RigDecodePort on Windows: see rig_decode_port.cpp for the other systems.
#include "core/rig/rig_decode_port.h"

#include <windows.h>

#include <chrono>

#include "core/rig/serial_win.h"

namespace gtty {

RigDecodePort::~RigDecodePort() { close(); }

bool RigDecodePort::supportedBaud(int baud) {
  switch (baud) {
    case 1200: case 2400: case 4800: case 9600: case 19200: case 38400: case 57600: case 115200: return true;
    default: return false;
  }
}

std::string RigDecodePort::clean(const char* data, size_t n) {
  std::string out;
  out.reserve(n);
  for (size_t i = 0; i < n; ++i) {
    unsigned char c = static_cast<unsigned char>(data[i]);
    if ((c >= 0x20 && c < 0x7f) || c == '\r' || c == '\n') out.push_back(static_cast<char>(c));
  }
  return out;
}

bool RigDecodePort::open(const std::string& device, int baud, std::string& err) {
  close();
  if (!supportedBaud(baud)) { err = "unsupported serial speed " + std::to_string(baud); return false; }
  int id = winserial::open(device, err);   // DTR and RTS are let go of there
  if (id < 0) return false;
  std::string why;
  if (!winserial::configure(id, baud, 8, 1.0, why)) {
    err = device + ": cannot set " + std::to_string(baud) + " baud (" + why + ")";
    winserial::close(id);
    return false;
  }
  PurgeComm(static_cast<HANDLE>(winserial::handle(id)), PURGE_RXCLEAR);   // whatever the radio sent before we listened
  fd_ = id;
  device_ = device;
  run_ = true;
  thread_ = std::thread([this] { loop(); });
  return true;
}

void RigDecodePort::close() {
  run_ = false;
  if (thread_.joinable()) thread_.join();
  if (fd_ >= 0) { winserial::close(fd_); fd_ = -1; }
  device_.clear();
}

void RigDecodePort::loop() {
  char buf[256];
  const HANDLE h = static_cast<HANDLE>(winserial::handle(fd_));
  while (run_) {
    DWORD n = 0;
    // Returns at once (the port's timeouts say so): nothing to wait on that would
    // not hold up a write to the same port.
    if (!ReadFile(h, buf, sizeof buf, &n, nullptr)) {
      const std::string why = winserial::lastError();
      DWORD errors = 0;
      // A framing error or an overrun is not the port going away.
      if (ClearCommError(h, &errors, nullptr) && errors != 0) continue;
      if (onError) onError(device_ + ": the port went away (" + why + ")");
      return;
    }
    if (n == 0) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
    if (muted_) continue;
    std::string text = clean(buf, n);
    if (!text.empty() && onText) onText(text);
  }
}

}  // namespace gtty
