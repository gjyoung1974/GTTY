// The mode the modem works in, shared by the receiver and the transmitter.
#pragma once

namespace gtty {

enum class ModemMode { Rtty, Psk31 };

// The name the mode goes by in the window, the logbook and spots.
inline const char* modemModeName(ModemMode m) { return m == ModemMode::Psk31 ? "PSK31" : "RTTY"; }
// fldigi's name for it, which loggers use over XML-RPC (modem.get_name, modem.set_by_name).
inline const char* fldigiModemName(ModemMode m) { return m == ModemMode::Psk31 ? "BPSK31" : "RTTY"; }

}  // namespace gtty
