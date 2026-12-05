// The mode the modem works in, shared by the receiver and the transmitter, and what
// each mode is called by the programs gtty talks to.
#pragma once
#include <cctype>
#include <cstddef>
#include <string>

namespace gtty {

enum class ModemMode {
  Rtty, Psk31, Psk63,
  Olivia4_125, Olivia4_250, Olivia8_250, Olivia8_500, Olivia16_500, Olivia16_1000, Olivia32_1000,
};

// The modem a mode runs on: the modes of one kind differ in its parameters only.
enum class ModemKind { Rtty, Psk, Olivia };

struct ModemInfo {
  ModemMode mode;
  ModemKind kind;
  const char* name;         // in the window, the logbook, the settings and spots
  const char* fldigiName;   // fldigi's name, which loggers use over XML-RPC (modem.get_name, modem.set_by_name)
  const char* adifMode;     // ADIF MODE
  const char* adifSubmode;  // ADIF SUBMODE, "" when the mode has none
  double baud;              // PSK: symbols per second
  int tones;                // Olivia: number of tones
  int bandwidthHz;          // Olivia: the band they take up
};

// In the order of the Mode control.
inline constexpr ModemInfo kModemTable[] = {
    {ModemMode::Rtty, ModemKind::Rtty, "RTTY", "RTTY", "RTTY", "", 0.0, 0, 0},
    {ModemMode::Psk31, ModemKind::Psk, "PSK31", "BPSK31", "PSK", "PSK31", 31.25, 0, 0},
    {ModemMode::Psk63, ModemKind::Psk, "PSK63", "BPSK63", "PSK", "PSK63", 62.5, 0, 0},
    // Olivia by tones / bandwidth: the combinations ADIF has submodes for.
    {ModemMode::Olivia4_125, ModemKind::Olivia, "OLIVIA 4/125", "OLIVIA-4/125", "OLIVIA", "OLIVIA 4/125", 0.0, 4, 125},
    {ModemMode::Olivia4_250, ModemKind::Olivia, "OLIVIA 4/250", "OLIVIA-4/250", "OLIVIA", "OLIVIA 4/250", 0.0, 4, 250},
    {ModemMode::Olivia8_250, ModemKind::Olivia, "OLIVIA 8/250", "OLIVIA-8/250", "OLIVIA", "OLIVIA 8/250", 0.0, 8, 250},
    {ModemMode::Olivia8_500, ModemKind::Olivia, "OLIVIA 8/500", "OLIVIA-8/500", "OLIVIA", "OLIVIA 8/500", 0.0, 8, 500},
    {ModemMode::Olivia16_500, ModemKind::Olivia, "OLIVIA 16/500", "OLIVIA-16/500", "OLIVIA", "OLIVIA 16/500", 0.0, 16, 500},
    {ModemMode::Olivia16_1000, ModemKind::Olivia, "OLIVIA 16/1000", "OLIVIA-16/1K", "OLIVIA", "OLIVIA 16/1000", 0.0, 16, 1000},
    {ModemMode::Olivia32_1000, ModemKind::Olivia, "OLIVIA 32/1000", "OLIVIA-32/1K", "OLIVIA", "OLIVIA 32/1000", 0.0, 32, 1000},
};
inline constexpr size_t kModemCount = sizeof kModemTable / sizeof kModemTable[0];

inline const ModemInfo& modemInfo(ModemMode m) {
  for (const auto& i : kModemTable)
    if (i.mode == m) return i;
  return kModemTable[0];
}

inline const char* modemModeName(ModemMode m) { return modemInfo(m).name; }
inline const char* fldigiModemName(ModemMode m) { return modemInfo(m).fldigiName; }
inline bool isPsk(ModemMode m) { return modemInfo(m).kind == ModemKind::Psk; }
inline bool isOlivia(ModemMode m) { return modemInfo(m).kind == ModemKind::Olivia; }
// PSK and Olivia go out as audio on a sideband and are tuned by one audio frequency, the
// middle of the signal; RTTY has its mark and space, and may be keyed.
inline bool isAudioMode(ModemMode m) { return modemInfo(m).kind != ModemKind::Rtty; }
// How wide the signal is: the symbol rate in PSK, the band of tones in Olivia, 0 in RTTY
// (whose width is its shift, a setting).
inline double modemWidthHz(ModemMode m) {
  const ModemInfo& i = modemInfo(m);
  return i.kind == ModemKind::Psk ? i.baud : i.kind == ModemKind::Olivia ? i.bandwidthHz : 0.0;
}
// Symbol rate of a PSK mode; PSK31's for a mode that is not PSK.
inline double pskBaud(ModemMode m) { return isPsk(m) ? modemInfo(m).baud : 31.25; }

// The mode with this name, gtty's or fldigi's, in any case. False when there is none.
inline bool modemFromName(const std::string& name, ModemMode& out) {
  auto same = [&](const char* s) {
    size_t i = 0;
    for (; i < name.size() && s[i]; ++i)
      if (std::toupper(static_cast<unsigned char>(name[i])) != std::toupper(static_cast<unsigned char>(s[i]))) return false;
    return i == name.size() && !s[i];
  };
  for (const auto& i : kModemTable)
    if (same(i.name) || same(i.fldigiName)) { out = i.mode; return true; }
  return false;
}

}  // namespace gtty
