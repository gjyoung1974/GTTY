// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The serial ports of a Windows machine: what the registry lists under
// HARDWARE\DEVICEMAP\SERIALCOMM, which every serial driver writes its ports to.
#include "core/rig/serial_ports.h"

#include <windows.h>

#include <algorithm>
#include <cstdlib>

namespace gtty {

std::vector<SerialPortInfo> listSerialPorts(const std::string&, const std::string&) {
  std::vector<SerialPortInfo> out;
  HKEY key;
  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) != ERROR_SUCCESS) return out;
  for (DWORD i = 0;; ++i) {
    char name[256], value[256];
    DWORD nameLen = sizeof name, valueLen = sizeof value - 1, type = 0;
    if (RegEnumValueA(key, i, name, &nameLen, nullptr, &type, reinterpret_cast<BYTE*>(value), &valueLen) != ERROR_SUCCESS) break;
    if (type != REG_SZ) continue;
    value[valueLen] = '\0';
    // The value's name is the driver's device ("\Device\Silabser0", "\Device\VCP0"):
    // a hint of which adapter the port is.
    std::string detail(name, nameLen);
    if (detail.rfind("\\Device\\", 0) == 0) detail.erase(0, 8);
    out.push_back({std::string(value), detail});
  }
  RegCloseKey(key);
  auto number = [](const std::string& s) { return s.rfind("COM", 0) == 0 ? std::atoi(s.c_str() + 3) : 1 << 30; };
  std::sort(out.begin(), out.end(), [&](const SerialPortInfo& a, const SerialPortInfo& b) {
    return number(a.path) != number(b.path) ? number(a.path) < number(b.path) : a.path < b.path;
  });
  return out;
}

}  // namespace gtty
