// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/rig/serial_win.h"

#ifdef _WIN32
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <mutex>

namespace gtty::winserial {

namespace {

struct Port {
  std::string name;   // upper case, without the \\.\ in front
  HANDLE h = INVALID_HANDLE_VALUE;
  bool dtr = false, rts = false;
  int users = 0;
};

std::mutex g_mu;
std::map<int, std::shared_ptr<Port>> g_ids;
int g_nextId = 0;

std::string canonical(std::string device) {
  if (device.rfind("\\\\.\\", 0) == 0) device.erase(0, 4);
  std::transform(device.begin(), device.end(), device.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return device;
}

std::shared_ptr<Port> find(int id) {
  auto it = g_ids.find(id);
  return it == g_ids.end() ? nullptr : it->second;
}

}  // namespace

std::string lastError() {
  const DWORD code = GetLastError();
  char buf[256] = "";
  const DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code,
                                 MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), buf, sizeof buf, nullptr);
  std::string s(buf, n);
  while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '.')) s.pop_back();
  return s.empty() ? "error " + std::to_string(code) : s;
}

int open(const std::string& device, std::string& err) {
  const std::string name = canonical(device);
  if (name.empty()) { err = "no serial port given"; return -1; }
  std::lock_guard<std::mutex> lock(g_mu);
  for (auto& [id, p] : g_ids) {
    if (p->name != name) continue;
    ++p->users;
    g_ids[g_nextId] = p;
    return g_nextId++;
  }
  // The \\.\ form is the one that also reaches COM10 and above.
  HANDLE h = CreateFileA(("\\\\.\\" + name).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) { err = device + ": " + lastError(); return -1; }
  // Both lines let go of, at once: one of them may key the transmitter. Not every
  // device has them, and it works without.
  DCB dcb{};
  dcb.DCBlength = sizeof dcb;
  if (GetCommState(h, &dcb)) {
    dcb.fBinary = TRUE;
    dcb.fDtrControl = DTR_CONTROL_DISABLE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fNull = FALSE;
    dcb.fAbortOnError = FALSE;
    SetCommState(h, &dcb);
  }
  EscapeCommFunction(h, CLRDTR);
  EscapeCommFunction(h, CLRRTS);
  // A read returns at once with what there is: reads and writes on one handle take
  // turns, and a read that waited would hold up the keyer's writes.
  COMMTIMEOUTS to{};
  to.ReadIntervalTimeout = MAXDWORD;
  to.WriteTotalTimeoutConstant = 2000;
  SetCommTimeouts(h, &to);
  auto p = std::make_shared<Port>();
  p->name = name;
  p->h = h;
  p->users = 1;
  g_ids[g_nextId] = p;
  return g_nextId++;
}

void close(int id) {
  std::lock_guard<std::mutex> lock(g_mu);
  auto p = find(id);
  if (!p) return;
  g_ids.erase(id);
  if (--p->users > 0) return;
  EscapeCommFunction(p->h, CLRDTR);
  EscapeCommFunction(p->h, CLRRTS);
  CloseHandle(p->h);
}

void* handle(int id) {
  std::lock_guard<std::mutex> lock(g_mu);
  auto p = find(id);
  return p ? p->h : nullptr;
}

bool setLine(int id, bool rts, bool on) {
  std::lock_guard<std::mutex> lock(g_mu);
  auto p = find(id);
  if (!p) return false;
  if (!EscapeCommFunction(p->h, rts ? (on ? SETRTS : CLRRTS) : (on ? SETDTR : CLRDTR))) return false;
  (rts ? p->rts : p->dtr) = on;
  return true;
}

bool getLine(int id, bool rts) {
  std::lock_guard<std::mutex> lock(g_mu);
  auto p = find(id);
  return p && (rts ? p->rts : p->dtr);
}

bool configure(int id, int baud, int dataBits, double stopBits, std::string& err) {
  std::lock_guard<std::mutex> lock(g_mu);
  auto p = find(id);
  if (!p) { err = "port not open"; return false; }
  DCB dcb{};
  dcb.DCBlength = sizeof dcb;
  if (!GetCommState(p->h, &dcb)) { err = "not a serial port (" + lastError() + ")"; return false; }
  dcb.BaudRate = static_cast<DWORD>(baud);
  dcb.ByteSize = static_cast<BYTE>(dataBits);
  dcb.Parity = NOPARITY;
  dcb.fParity = FALSE;
  dcb.StopBits = stopBits >= 1.75 ? TWOSTOPBITS : stopBits >= 1.25 ? ONE5STOPBITS : ONESTOPBIT;
  // Setting the port's state also sets the two lines, to what the state says: keep
  // them as they are now, for someone else may be keying with one.
  dcb.fDtrControl = p->dtr ? DTR_CONTROL_ENABLE : DTR_CONTROL_DISABLE;
  dcb.fRtsControl = p->rts ? RTS_CONTROL_ENABLE : RTS_CONTROL_DISABLE;
  if (!SetCommState(p->h, &dcb)) { err = lastError(); return false; }
  return true;
}

}  // namespace gtty::winserial
#endif
