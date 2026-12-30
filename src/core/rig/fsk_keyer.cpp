// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/rig/fsk_keyer.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#if defined(__linux__)
#include <asm/termbits.h>  // struct termios2, BOTHER (do not include <termios.h> here)
#else
#include <termios.h>
#endif
#if defined(__APPLE__)
#include <IOKit/serial/ioss.h>  // IOSSIOSPEED: non-POSIX baud rates (header-only)
#endif

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <climits>
#include <cstdlib>
#include <cstring>

namespace gtty {

namespace {

// Bytes still waiting in the kernel's transmit queue, or -1 where the platform
// cannot report it. On Linux that is what the kernel holds and no more: bytes
// handed on to a USB adapter or sitting in a UART's FIFO are not counted, so an
// empty queue does not mean a quiet line and uartLoop() keeps time as well.
// macOS defines TIOCOUTQ but its USB serial drivers do not keep a meaningful
// queue depth, so there the keyer calls tcdrain() instead.
int outputQueued(int fd) {
#if defined(__linux__) && defined(TIOCOUTQ)
  int outq = 0;
  if (ioctl(fd, TIOCOUTQ, &outq) < 0) return -1;
  return outq;
#else
  (void)fd;
  return -1;
#endif
}

// Block until the port has sent everything queued. Only used where
// outputQueued() cannot report, so on Linux it is unreachable -- and tcdrain()
// is not even declared there, since <termios.h> may not be included alongside
// <asm/termbits.h>.
void drainOutput(int fd) {
#if defined(__linux__)
  (void)fd;
#else
  ::tcdrain(fd);
#endif
}

}  // namespace

FskKeyer::~FskKeyer() { close(); }

std::string& FskKeyer::sysfsRoot() {
  static std::string root = "/sys";
  return root;
}

// The kernel driver behind a serial port ("ftdi_sio", "cp210x", "serial8250"), from
// sysfs; empty where there is none to be found (a pty, or not Linux).
std::string FskKeyer::portDriver(const std::string& device, const std::string& sysfs) {
  char real[PATH_MAX];
  if (!realpath(device.c_str(), real)) return {};   // /dev/serial/by-id/... is a link
  std::string name = real;
  name.erase(0, name.rfind('/') + 1);
  char link[PATH_MAX];
  ssize_t n = readlink((sysfs + "/class/tty/" + name + "/device/driver").c_str(), link, sizeof link - 1);
  if (n <= 0) return {};
  std::string driver(link, static_cast<size_t>(n));
  driver.erase(0, driver.rfind('/') + 1);
  return driver;
}

// An FTDI chip has no frame of five data bits: asked for one it sends eight, and ftdi_sio
// takes CS5 without an error and reads it back as set. An FT232R goes no lower than 183
// baud either, and the driver's divisor for 45 wraps round to some 2650. The characters
// then go out as bursts of a few milliseconds that no RTTY receiver reads, with mark in
// between: a carrier that stays up and says nothing (issue #111).
bool FskKeyer::uartCannotSendBaudot(const std::string& driver) { return driver == "ftdi_sio"; }

bool FskKeyer::open(const std::string& device, Method m, const RttyParams& p, bool invert,
                    std::string& err) {
  close();
  method_ = m;
  { std::lock_guard<std::mutex> lk(paramsMu_); params_ = p; }
  invert_ = invert;
  fd_ = ::open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (fd_ < 0) { err = std::string("open ") + device + ": " + strerror(errno); return false; }
  int flags = fcntl(fd_, F_GETFL);
  fcntl(fd_, F_SETFL, flags & ~O_NONBLOCK);
  // Opening a serial port asserts DTR and RTS. Let go of both: the line that does
  // not key FSK may be the rig's PTT input (Yaesu RPTT SELECT = RTS), and left
  // asserted it holds the transmitter keyed for as long as the port is open.
  // Not an error where the device has no modem lines (a pty in the tests).
  int both = TIOCM_DTR | TIOCM_RTS;
  ioctl(fd_, TIOCMBIC, &both);
  if (method_ == Method::Uart) {
    // The driver would take the settings and the chip not keep them: say so now, and not
    // with a transmission that nobody can read.
    if (uartCannotSendBaudot(portDriver(device))) {
      err = device + ": an FTDI adapter cannot send RTTY through its UART (no fewer than seven data bits, "
            "and not at this rate); use FSK via DTR or RTS, or AFSK";
      ::close(fd_);
      fd_ = -1;
      return false;
    }
    if (!configureUart(err)) { ::close(fd_); fd_ = -1; return false; }
  } else {
    setLine(true);  // idle at mark
  }
  run_ = true;
  thread_ = std::thread([this] {
    if (method_ == Method::Uart) uartLoop(); else bitbangLoop();
  });
  return true;
}

// A UART has one stop bit or two: two for the settings 1.5 and 2 (with five data bits most
// send 1.5 for it), one for 1.
unsigned FskKeyer::uartStopFlag() const { return params().stopBits < 1.25 ? 0 : CSTOPB; }

#if defined(__linux__)

#if defined(TCGETS2) && defined(TCSETS2)

// Linux: termios2 carries an arbitrary integer baud rate in c_ispeed/c_ospeed
// once BOTHER replaces the rate constant in c_cflag.
bool FskKeyer::configureUart(std::string& err) {
  struct termios2 tio{};
  if (ioctl(fd_, TCGETS2, &tio) < 0) { err = std::string("TCGETS2: ") + strerror(errno); return false; }
  tio.c_cflag &= ~(CBAUD | CSIZE | PARENB | CRTSCTS | CSTOPB);
  tio.c_cflag |= BOTHER | CS5 | uartStopFlag() | CREAD | CLOCAL;  // 5 data bits, no parity
  tio.c_iflag = 0;
  tio.c_oflag = 0;
  tio.c_lflag = 0;
  int speed = static_cast<int>(std::lround(params().baud));
  tio.c_ispeed = speed;
  tio.c_ospeed = speed;
  if (ioctl(fd_, TCSETS2, &tio) < 0) { err = std::string("TCSETS2: ") + strerror(errno); return false; }
  return true;
}

#else

// powerpc has no termios2/TCGETS2. Its struct termios itself carries
// c_ispeed/c_ospeed, and plain TCGETS/TCSETS pass them to the kernel, which
// keeps them when BOTHER in c_cflag marks the rate as an arbitrary one.
// Clearing CIBAUD makes the input rate follow the output rate.
bool FskKeyer::configureUart(std::string& err) {
  struct termios tio{};
  if (ioctl(fd_, TCGETS, &tio) < 0) { err = std::string("TCGETS: ") + strerror(errno); return false; }
  tio.c_cflag &= ~(CBAUD | CIBAUD | CSIZE | PARENB | CRTSCTS | CSTOPB);
  tio.c_cflag |= BOTHER | CS5 | uartStopFlag() | CREAD | CLOCAL;  // 5 data bits, no parity
  tio.c_iflag = 0;
  tio.c_oflag = 0;
  tio.c_lflag = 0;
  int speed = static_cast<int>(std::lround(params().baud));
  tio.c_ispeed = speed;
  tio.c_ospeed = speed;
  if (ioctl(fd_, TCSETS, &tio) < 0) { err = std::string("TCSETS: ") + strerror(errno); return false; }
  return true;
}

#endif

#else

// macOS/BSD: set the frame format with POSIX termios, then the non-standard
// baud rate with IOSSIOSPEED, which must come after tcsetattr() and which the
// driver may refuse for a rate as low as 45 baud (FTDI accepts it; some CP210x
// and CDC-ACM drivers do not, in which case use FSK via DTR/RTS or AFSK).
bool FskKeyer::configureUart(std::string& err) {
  struct termios tio{};
  if (tcgetattr(fd_, &tio) < 0) { err = std::string("tcgetattr: ") + strerror(errno); return false; }
  cfmakeraw(&tio);
  tio.c_cflag &= ~(CSIZE | PARENB | CRTSCTS | CSTOPB);
  tio.c_cflag |= CS5 | uartStopFlag() | CREAD | CLOCAL;  // 5 data bits, no parity
  if (tcsetattr(fd_, TCSANOW, &tio) < 0) { err = std::string("tcsetattr: ") + strerror(errno); return false; }
#if defined(IOSSIOSPEED)
  speed_t speed = static_cast<speed_t>(std::lround(params().baud));
  if (ioctl(fd_, IOSSIOSPEED, &speed) < 0) {
    err = "IOSSIOSPEED " + std::to_string(speed) + " baud: " + strerror(errno) +
          " (this serial driver will not take the RTTY baud rate; use FSK via DTR/RTS or AFSK)";
    return false;
  }
#else
  err = "custom baud rates are not supported on this platform";
  return false;
#endif
  return true;
}

#endif

void FskKeyer::setParams(const RttyParams& p) {
  { std::lock_guard<std::mutex> lk(paramsMu_); params_ = p; }
  paramsVersion_.fetch_add(1);
}

void FskKeyer::close() {
  run_ = false;
  active_ = false;
  if (thread_.joinable()) thread_.join();
  if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
}

void FskKeyer::start() { active_ = true; }
void FskKeyer::stop() { active_ = false; }

void FskKeyer::setLine(bool mark) {
  if (fd_ < 0) return;
  bool asserted = invert_ ? mark : !mark;  // default: mark = line negative/de-asserted (like TXD idle)
  int flag = method_ == Method::Rts ? TIOCM_RTS : TIOCM_DTR;
  ioctl(fd_, asserted ? TIOCMBIS : TIOCMBIC, &flag);
}

void FskKeyer::uartLoop() {
  using Clock = std::chrono::steady_clock;
  int seenVersion = paramsVersion_.load();
  // When the UART will have sent everything written so far, going by the clock: start
  // bit, five data bits and the stop bits, at the whole-number rate the port is set to.
  // A write returns as soon as the driver has the byte, and TIOCOUTQ counts only what
  // the kernel still holds: a USB adapter takes a whole message into its own buffer at
  // once (an FT232R holds 256 bytes, 45 seconds at 45 baud) and a 16550 takes 16, and
  // the queue then reads empty while the text is still going out. Without the clock the
  // transmission was over as soon as it had begun, and PTT dropped on the first
  // characters (issue #111). A UART that sends 1.5 stop bits for five data bits is half
  // a bit ahead of this for each character, which it spends at mark.
  Clock::time_point due = Clock::now();
  while (run_) {
    if (paramsVersion_.load() != seenVersion) {
      seenVersion = paramsVersion_.load();
      std::string err;
      configureUart(err);
    }
    const auto charTime = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>((uartStopFlag() ? 8.0 : 7.0) / std::max(1.0, std::round(params().baud))));
    uint8_t code;
    bool have = queue_.pop(&code, 1) == 1;
    bool idleFill = false;
    if (!have && active_ && diddle_) { code = 0x1f; have = true; idleFill = true; }
    if (!have) {
      // Busy until the UART has finished what is in flight.
      busy_ = Clock::now() < due || outputQueued(fd_) > 0;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    busy_ = !idleFill;  // idle diddles do not count as pending work
    code &= 0x1f;
    const auto now = Clock::now();
    if (due < now) due = now;
    if (::write(fd_, &code, 1) == 1) {
      due += charTime;
      if (onCodeSent) onCodeSent(code);
    }
    // Pace: at most one character ahead of the UART, so echo and the end of the
    // transmission track the actual keying and a cleared queue stops it within a
    // character. By the queue where the kernel reports one, and by the clock in any case.
    if (outputQueued(fd_) < 0) drainOutput(fd_);  // no queue depth to poll (macOS)
    while (run_ && (outputQueued(fd_) > 1 || due - Clock::now() > charTime))
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

void FskKeyer::bitbangLoop() {
  auto next = std::chrono::steady_clock::now();
  while (run_) {
    uint8_t code;
    bool have = queue_.pop(&code, 1) == 1;
    bool idleFill = false;
    if (!have && active_ && diddle_) { code = 0x1f; have = true; idleFill = true; }
    if (!have) {
      busy_ = false;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      next = std::chrono::steady_clock::now();
      continue;
    }
    busy_ = !idleFill;  // idle diddles do not count as pending work
    if (onCodeSent) onCodeSent(code & 0x1f);
    const double bitNs = 1e9 / params().baud;
    // Absolute deadlines, so the sleeps cannot accumulate drift over a transmission.
    auto sendBit = [&](bool mark, double lengthBits) {
      setLine(mark);
      next += std::chrono::nanoseconds(static_cast<long long>(bitNs * lengthBits));
      std::this_thread::sleep_until(next);
    };
    sendBit(false, 1.0);  // start
    for (int b = 0; b < 5; ++b) sendBit((code >> b) & 1, 1.0);
    sendBit(true, params().stopBits);  // stop
  }
  setLine(true);
}

}  // namespace gtty
