// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Serial ports on Windows, for the *_win.cpp files in this directory.
//
// Windows opens a COM port for one user at a time, where Linux and macOS let the FSK
// keyer, the PTT line and the radio's decode output share a port (DTR keys FSK while RTS
// keys PTT, on many interfaces). So the port is opened once here and handed out again to
// whoever asks for the same one: each gets an id of its own, which stands where the
// other systems keep a file descriptor, and the port closes with the last of them.
#pragma once
#ifdef _WIN32
#include <string>

namespace gtty::winserial {

// Opens `device` ("COM5", or the full "\\.\COM5"), or joins those who have it open.
// A port opened for the first time has DTR and RTS released, and reads that return at
// once with what has arrived. Returns an id (>= 0), or -1 with `err`.
int open(const std::string& device, std::string& err);
void close(int id);

// The port's handle (a HANDLE), or nullptr.
void* handle(int id);

// DTR or RTS, one at a time, the other left as it is. The state is kept here: Windows
// does not report what an output line is set to.
bool setLine(int id, bool rts, bool on);
bool getLine(int id, bool rts);

// Speed and frame (the rest of the port's settings stay): stopBits is 1, 1.5 or 2.
bool configure(int id, int baud, int dataBits, double stopBits, std::string& err);

// The text of GetLastError().
std::string lastError();

}  // namespace gtty::winserial
#endif
