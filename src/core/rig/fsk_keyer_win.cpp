// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// FskKeyer on Windows (experimental: not yet tried on a radio). See fsk_keyer.cpp for
// the other systems, whose keying loops these follow, and serial_win.h for how the port
// is shared with the PTT line.
//
//   Uart      - the port itself at the RTTY baud rate, 5 data bits and 1.5 stop bits
//               (Windows has no 5N2, and a UART sends 1.5 for that setting anyway).
//               Whether a rate of 45 baud is taken is up to the adapter's driver. FTDI's
//               takes it, but the chip sends no fewer than seven data bits (issue #111):
//               what it does with this setting here has not been tried.
//   Dtr / Rts - the handshake line, timed here. Windows' timer ticks every 15 ms unless
//               asked for more, which is most of a 22 ms bit, so the loop asks for 1 ms
//               and waits out the last of each bit without sleeping.
#include "core/rig/fsk_keyer.h"

#include <windows.h>
#include <mmsystem.h>   // timeBeginPeriod

#include <algorithm>
#include <chrono>
#include <cmath>

#include "core/rig/serial_win.h"

namespace gtty {

namespace {

using Clock = std::chrono::steady_clock;

// Bytes the driver still holds, or -1. Many USB adapters report nothing here (the
// bytes are in the adapter by then), so the UART loop keeps time as well.
int outputQueued(void* h) {
  DWORD errors = 0;
  COMSTAT st{};
  if (!ClearCommError(static_cast<HANDLE>(h), &errors, &st)) return -1;
  return static_cast<int>(st.cbOutQue);
}

}  // namespace

FskKeyer::~FskKeyer() { close(); }

bool FskKeyer::open(const std::string& device, Method m, const RttyParams& p, bool invert,
                    std::string& err) {
  close();
  method_ = m;
  { std::lock_guard<std::mutex> lk(paramsMu_); params_ = p; }
  invert_ = invert;
  fd_ = winserial::open(device, err);
  if (fd_ < 0) { err = "open " + err; return false; }
  if (method_ == Method::Uart) {
    if (!configureUart(err)) { winserial::close(fd_); fd_ = -1; return false; }
  } else {
    setLine(true);  // idle at mark
  }
  run_ = true;
  thread_ = std::thread([this] {
    if (method_ == Method::Uart) uartLoop(); else bitbangLoop();
  });
  return true;
}

// Linux only: there the FTDI driver takes settings its chips cannot keep (fsk_keyer.cpp).
std::string& FskKeyer::sysfsRoot() { static std::string root; return root; }
std::string FskKeyer::portDriver(const std::string&, const std::string&) { return {}; }
bool FskKeyer::uartCannotSendBaudot(const std::string&) { return false; }

bool FskKeyer::configureUart(std::string& err) {
  const int speed = static_cast<int>(std::lround(params().baud));
  std::string why;
  if (!winserial::configure(fd_, speed, 5, params().stopBits < 1.25 ? 1.0 : 1.5, why)) {
    err = std::to_string(speed) + " baud, 5 data bits: " + why +
          " (this serial driver will not take the RTTY baud rate; use FSK via DTR/RTS or AFSK)";
    return false;
  }
  return true;
}

void FskKeyer::setParams(const RttyParams& p) {
  { std::lock_guard<std::mutex> lk(paramsMu_); params_ = p; }
  paramsVersion_.fetch_add(1);
}

void FskKeyer::close() {
  run_ = false;
  active_ = false;
  if (thread_.joinable()) thread_.join();
  if (fd_ >= 0) { winserial::close(fd_); fd_ = -1; }
}

void FskKeyer::start() { active_ = true; }
void FskKeyer::stop() { active_ = false; }

void FskKeyer::setLine(bool mark) {
  if (fd_ < 0) return;
  bool asserted = invert_ ? mark : !mark;  // default: mark = line negative/de-asserted (like TXD idle)
  winserial::setLine(fd_, method_ == Method::Rts, asserted);
}

void FskKeyer::uartLoop() {
  void* const h = winserial::handle(fd_);
  int seenVersion = paramsVersion_.load();
  // When the UART will have sent everything written so far, going by the clock: start
  // bit, five data bits and the 1.5 stop bits, at the whole-number rate the port is set
  // to. A write returns as soon as the driver has the byte, and the adapters that take
  // it all at once report an empty queue while they are still sending, so this is what
  // keeps the echo, busy() and the end of the transmission with the keying.
  Clock::time_point due = Clock::now();
  while (run_) {
    if (paramsVersion_.load() != seenVersion) {
      seenVersion = paramsVersion_.load();
      std::string err;
      configureUart(err);
    }
    const auto charTime = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>((params().stopBits < 1.25 ? 7.0 : 7.5) / std::max(1.0, std::round(params().baud))));
    uint8_t code;
    bool have = queue_.pop(&code, 1) == 1;
    bool idleFill = false;
    if (!have && active_ && diddle_) { code = 0x1f; have = true; idleFill = true; }
    if (!have) {
      busy_ = Clock::now() < due || outputQueued(h) > 0;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    busy_ = !idleFill;  // idle diddles do not count as pending work
    code &= 0x1f;
    DWORD wrote = 0;
    const auto now = Clock::now();
    if (due < now) due = now;
    if (WriteFile(static_cast<HANDLE>(h), &code, 1, &wrote, nullptr) && wrote == 1) {
      due += charTime;
      if (onCodeSent) onCodeSent(code);
    }
    // Pace: at most one character ahead of the UART, by the queue where the driver
    // reports one and by the clock in any case.
    while (run_ && (outputQueued(h) > 1 || due - Clock::now() > charTime))
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

void FskKeyer::bitbangLoop() {
  timeBeginPeriod(1);
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
  auto next = Clock::now();
  while (run_) {
    uint8_t code;
    bool have = queue_.pop(&code, 1) == 1;
    bool idleFill = false;
    if (!have && active_ && diddle_) { code = 0x1f; have = true; idleFill = true; }
    if (!have) {
      busy_ = false;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      next = Clock::now();
      continue;
    }
    busy_ = !idleFill;  // idle diddles do not count as pending work
    if (onCodeSent) onCodeSent(code & 0x1f);
    const double bitNs = 1e9 / params().baud;
    // Absolute deadlines, so the waits cannot accumulate drift over a transmission.
    // Sleep to within 2 ms of each, then watch the clock: a sleep here ends up to a
    // millisecond late even at the 1 ms timer, which is 5% of a bit.
    auto sendBit = [&](bool mark, double lengthBits) {
      setLine(mark);
      next += std::chrono::nanoseconds(static_cast<long long>(bitNs * lengthBits));
      const auto early = next - std::chrono::milliseconds(2);
      if (Clock::now() < early) std::this_thread::sleep_until(early);
      while (Clock::now() < next) YieldProcessor();
    };
    sendBit(false, 1.0);  // start
    for (int b = 0; b < 5; ++b) sendBit((code >> b) & 1, 1.0);
    sendBit(true, params().stopBits);  // stop
  }
  setLine(true);
  timeEndPeriod(1);
}

}  // namespace gtty
