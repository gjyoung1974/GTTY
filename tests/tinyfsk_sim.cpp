// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// A TinyFSK adapter to point gtty at, with no adapter, no rig and no radio: the TinyFSK
// 1.1.0 sketch (tinyfsk_sim.h) on a pseudo-terminal, at its real speed. It prints what the
// adapter was told and what it keyed, reads the characters back from its FSK pin, and can
// write that pin as AFSK audio for a decoder to read.
//
//   build/tests/tinyfsk_sim --wav keyed.wav
//   build/src/cli/gtty-cli tinyfsk /dev/pts/N --text "RYRY DE N0CALL K"
//   build/src/cli/gtty-cli decode keyed.wav
//
// Not a ctest: tests/test_tinyfsk_keyer.cpp is the one that passes or fails.
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "tinyfsk_sim.h"

namespace {

std::atomic<bool> g_stop{false};
void onSignal(int) { g_stop = true; }

// The FSK pin as audio: a tone for mark and one for space while PTT is keyed, silence
// between transmissions (half a second of it at most). 16-bit mono.
class Wav {
 public:
  static constexpr int kRate = 48000;
  bool open(const std::string& path, double markHz, double spaceHz) {
    f_ = std::fopen(path.c_str(), "wb");
    if (!f_) return false;
    markHz_ = markHz;
    spaceHz_ = spaceHz;
    uint8_t header[44] = {};
    std::fwrite(header, 1, sizeof header, f_);
    silence(0.2);
    return true;
  }
  // The pins changed at `us`: what they were until then goes out.
  void pin(int64_t us, bool ptt, bool mark) {
    if (!f_) return;
    double seconds = static_cast<double>(us - lastUs_) / 1e6;
    if (ptt_) tone(seconds, mark_ ? markHz_ : spaceHz_);
    else if (keyedOnce_) silence(std::min(seconds, 0.5));
    lastUs_ = us;
    keyedOnce_ = keyedOnce_ || ptt;
    ptt_ = ptt;
    mark_ = mark;
  }
  void close() {
    if (!f_) return;
    silence(0.3);
    uint32_t bytes = static_cast<uint32_t>(samples_ * 2);
    uint8_t h[44];
    auto u32 = [&](int at, uint32_t v) { for (int i = 0; i < 4; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i)); };
    auto u16 = [&](int at, uint16_t v) { h[at] = static_cast<uint8_t>(v); h[at + 1] = static_cast<uint8_t>(v >> 8); };
    std::memcpy(h, "RIFF", 4);
    u32(4, 36 + bytes);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    u32(16, 16);
    u16(20, 1);
    u16(22, 1);
    u32(24, kRate);
    u32(28, kRate * 2);
    u16(32, 2);
    u16(34, 16);
    std::memcpy(h + 36, "data", 4);
    u32(40, bytes);
    std::fseek(f_, 0, SEEK_SET);
    std::fwrite(h, 1, sizeof h, f_);
    std::fclose(f_);
    f_ = nullptr;
  }
  double seconds() const { return static_cast<double>(samples_) / kRate; }

 private:
  void put(int n, double hz) {
    std::vector<int16_t> buf(static_cast<size_t>(n));
    const double step = 2.0 * M_PI * hz / kRate;
    for (int i = 0; i < n; ++i) {
      buf[static_cast<size_t>(i)] = hz > 0 ? static_cast<int16_t>(std::lrint(16000.0 * std::sin(phase_))) : 0;
      phase_ = std::fmod(phase_ + step, 2.0 * M_PI);
    }
    std::fwrite(buf.data(), 2, buf.size(), f_);
    samples_ += n;
  }
  // The length carried over, so that many short pieces add up to the right time.
  void tone(double seconds, double hz) {
    owed_ += seconds * kRate;
    int n = static_cast<int>(owed_);
    owed_ -= n;
    put(n, hz);
  }
  void silence(double seconds) { tone(seconds, 0); }

  FILE* f_ = nullptr;
  double markHz_ = 2125, spaceHz_ = 2295, phase_ = 0, owed_ = 0;
  int64_t lastUs_ = 0;
  long samples_ = 0;
  bool ptt_ = false, mark_ = true, keyedOnce_ = false;
};

const char* const kUsage =
    "usage: tinyfsk_sim [options]\n"
    "A TinyFSK 1.1.0 adapter on a pseudo-terminal, for gtty to key. Ctrl-C ends it.\n"
    "  --link PATH        a symbolic link to the port, for a name that stays the same\n"
    "  --wav FILE         write what the FSK pin keyed as AFSK audio (48 kHz)\n"
    "  --mark HZ          the mark tone in that file (2125)\n"
    "  --shift HZ         space is this far above mark (170)\n"
    "  --radio-mark-low   the radio on the FSK pin takes LOW as mark (gtty's Invert FSK polarity)\n"
    "  --eeprom FILE      keep the adapter's speed and polarity in FILE, as its EEPROM does\n"
    "  --boot-ms N        time in the boot loader after a reset (1500)\n"
    "  --no-reset         the board does not reset when its port is opened\n"
    "  --silent           an adapter that writes nothing back\n"
    "  --at-once          bytes reach the adapter's 63-byte buffer as fast as they are written\n"
    "  --speedup N        run the adapter's clock N times faster (1; the audio keeps its own time)\n"
    "  --codes            print every Baudot code as it is keyed\n";

}  // namespace

int main(int argc, char** argv) {
  TinyFskSim::Options o;
  o.speedup = 1;
  o.bootMs = 1500;
  o.resetOnOpen = true;
  std::string link, wavPath;
  double markHz = 2125, shiftHz = 170;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "tinyfsk_sim: %s needs a value\n%s", a.c_str(), kUsage);
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--link") link = next();
    else if (a == "--wav") wavPath = next();
    else if (a == "--mark") markHz = std::atof(next().c_str());
    else if (a == "--shift") shiftHz = std::atof(next().c_str());
    else if (a == "--radio-mark-low") o.radioMarkHigh = false;
    else if (a == "--eeprom") o.eepromPath = next();
    else if (a == "--boot-ms") o.bootMs = std::atoi(next().c_str());
    else if (a == "--no-reset") o.resetOnOpen = false;
    else if (a == "--silent") o.silent = true;
    else if (a == "--at-once") o.wireBaud = 0;
    else if (a == "--speedup") o.speedup = std::atof(next().c_str());
    else if (a == "--codes") o.logCodes = true;
    else if (a == "--help" || a == "-h") {
      std::fputs(kUsage, stdout);
      return 0;
    } else {
      std::fprintf(stderr, "tinyfsk_sim: unknown option %s\n%s", a.c_str(), kUsage);
      return 2;
    }
  }
  if (o.speedup <= 0 || o.bootMs < 0 || markHz <= 0 || markHz + shiftHz <= 0) {
    std::fprintf(stderr, "tinyfsk_sim: a value is out of range\n%s", kUsage);
    return 2;
  }

  Wav wav;
  if (!wavPath.empty() && !wav.open(wavPath, markHz, markHz + shiftHz)) {
    std::fprintf(stderr, "tinyfsk_sim: %s: %s\n", wavPath.c_str(), std::strerror(errno));
    return 1;
  }

  TinyFskSim sim(o);
  sim.onLog = [](double t, const std::string& what) {
    std::printf("[%9.3f] %s\n", t, what.c_str());
    std::fflush(stdout);
  };
  sim.onPin = [&wav](int64_t us, bool ptt, bool mark) { wav.pin(us, ptt, mark); };
  if (!sim.open()) {
    std::fprintf(stderr, "tinyfsk_sim: no pseudo-terminal: %s\n", std::strerror(errno));
    return 1;
  }
  std::string port = sim.device();
  if (!link.empty()) {
    ::unlink(link.c_str());
    if (::symlink(port.c_str(), link.c_str()) != 0) {
      std::fprintf(stderr, "tinyfsk_sim: %s: %s\n", link.c_str(), std::strerror(errno));
      return 1;
    }
    port = link;
  }
  auto first = sim.seen();
  std::printf("TinyFSK 1.1.0 on %s  (%.2f baud, mark = %s; the radio takes %s as mark)\n", port.c_str(), first.baud,
              first.markHigh ? "HIGH" : "LOW", o.radioMarkHigh ? "HIGH" : "LOW");
  std::printf("  gtty-cli tinyfsk %s --text \"RYRY DE N0CALL K\"\n", port.c_str());
  std::printf("  gtty: Preferences > Transmit > Method \"TinyFSK (serial)\", FSK serial device %s\n", port.c_str());
  std::fflush(stdout);

  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);
  while (!g_stop) std::this_thread::sleep_for(std::chrono::milliseconds(50));

  auto s = sim.seen();
  sim.close();
  wav.close();
  if (!link.empty()) ::unlink(link.c_str());
  std::printf("\n%d transmission(s), %d codes keyed, %d read back, %d framing error(s), %d cut short by PTT\n", s.keyed, s.codes,
              s.rxCodes, s.framingErrors, s.cutShort);
  std::printf("%d abort(s), %d reset(s), %d EEPROM write(s)\n", s.aborts, s.resets, s.eepromWrites);
  if (s.minStartBits > 0) std::printf("shortest start bit %.2f bits, shortest stop %.2f bits\n", s.minStartBits, s.minStopBits);
  if (s.overflows || s.lostInBoot || s.bufferWraps || s.badLookups) {
    std::printf("LOST: %d byte(s) to a full serial buffer, %d written during boot, %d send-buffer wrap(s), %d byte(s) over 126\n",
                s.overflows, s.lostInBoot, s.bufferWraps, s.badLookups);
  }
  if (!wavPath.empty()) std::printf("%s: %.1f s\n", wavPath.c_str(), wav.seconds());
  return 0;
}
