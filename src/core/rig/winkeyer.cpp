// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#define _DEFAULT_SOURCE
#include "core/rig/winkeyer.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "core/modem/cw.h"

namespace gtty {

namespace {

using Clock = std::chrono::steady_clock;
using Ms = std::chrono::milliseconds;

constexpr uint8_t kAdmin = 0x00, kHostOpen = 0x02, kHostClose = 0x03;
constexpr uint8_t kSetSpeed = 0x02, kClear = 0x0A, kKeyImmediate = 0x0B, kSetMode = 0x0E;
constexpr uint8_t kModeSerialEcho = 0x04;   // the rest of the register 0: iambic B, the paddle watchdog on
constexpr uint8_t kXoff = 0x01, kBreakIn = 0x02, kBusy = 0x04;

// The keyer's answer to host open is waited for this long, this many times: one that
// restarts when its port is opened (an Arduino that speaks the protocol) is deaf at first.
constexpr int kOpenWaitMs = 1200;
constexpr int kOpenTries = 3;
// Characters written ahead of the one being sent: well short of the keyer's 160, of which
// it calls 107 full.
constexpr size_t kWindow = 32;
// A character the keyer has not reported this long after it was due is taken as sent.
constexpr int kEchoGraceMs = 1500;
// "Not busy" is about what the keyer had this long ago, not about what was written since.
constexpr int kIdleSettleMs = 300;

bool writeAll(int fd, const void* data, size_t len) {
  const auto* p = static_cast<const uint8_t*>(data);
  size_t off = 0;
  auto until = Clock::now() + Ms(1000);
  while (off < len) {
    ssize_t n = ::write(fd, p + off, len - off);
    if (n > 0) { off += static_cast<size_t>(n); continue; }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && Clock::now() < until) {
      std::this_thread::sleep_for(Ms(1));
      continue;
    }
    return false;
  }
  return true;
}

// What the keyer has written, added to `out`. False when the port has failed.
bool readSome(int fd, std::string& out) {
  for (;;) {
    char buf[256];
    ssize_t n = ::read(fd, buf, sizeof buf);
    if (n > 0) { out.append(buf, static_cast<size_t>(n)); continue; }
    if (n == 0) return true;
    if (errno == EINTR) continue;
    return errno == EAGAIN || errno == EWOULDBLOCK;
  }
}

// Waits for the keyer to write something, for wake(), or for `ms` (-1: as long as it takes).
void waitEvent(int fd, int wakeFd, int ms) {
  pollfd fds[2];
  nfds_t nfds = 0;
  if (fd >= 0) fds[nfds++] = {fd, POLLIN, 0};
  if (wakeFd >= 0) fds[nfds++] = {wakeFd, POLLIN, 0};
  if (nfds == 0) return;
  if (::poll(fds, nfds, ms) > 0 && wakeFd >= 0 && (fds[nfds - 1].revents & POLLIN)) {
    char buf[64];
    while (::read(wakeFd, buf, sizeof buf) > 0) {}
  }
}

bool openWakePipe(int fds[2]) {
  if (::pipe(fds) != 0) return false;
  for (int i = 0; i < 2; ++i) {
    int fl = ::fcntl(fds[i], F_GETFL);
    int fdfl = ::fcntl(fds[i], F_GETFD);
    if (fl < 0 || fdfl < 0 || ::fcntl(fds[i], F_SETFL, fl | O_NONBLOCK) < 0 ||
        ::fcntl(fds[i], F_SETFD, fdfl | FD_CLOEXEC) < 0) {
      int e = errno;
      ::close(fds[0]);
      ::close(fds[1]);
      errno = e;
      return false;
    }
  }
  return true;
}

bool configurePort(int fd, std::string& err) {
  termios tio{};
  if (::tcgetattr(fd, &tio) != 0) { err = std::strerror(errno); return false; }
  ::cfmakeraw(&tio);
  tio.c_cflag &= ~static_cast<tcflag_t>(CSIZE | PARENB | CRTSCTS);
  tio.c_cflag |= CS8 | CSTOPB | CLOCAL | CREAD;
  tio.c_iflag &= ~static_cast<tcflag_t>(IXON | IXOFF | IXANY);
  tio.c_cc[VMIN] = 0;
  tio.c_cc[VTIME] = 0;
  if (::cfsetispeed(&tio, B1200) != 0 || ::cfsetospeed(&tio, B1200) != 0 || ::tcsetattr(fd, TCSANOW, &tio) != 0) {
    err = std::strerror(errno);
    return false;
  }
  return true;
}

}  // namespace

WinKeyer::~WinKeyer() { close(); }

bool WinKeyer::open(const std::string& device, std::string& err) {
  close();
  int fd = ::open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (fd < 0) {
    err = device + ": " + std::strerror(errno);
    return false;
  }
  if (!configurePort(fd, err)) {
    err = device + ": " + err;
    ::close(fd);
    return false;
  }
  int wakeFds[2];
  if (!openWakePipe(wakeFds)) {
    err = device + ": " + std::strerror(errno);
    ::close(fd);
    return false;
  }
  // The keyer takes its power from DTR on a real serial port, with RTS off.
  int dtr = TIOCM_DTR, rts = TIOCM_RTS;
  ::ioctl(fd, TIOCMBIS, &dtr);
  ::ioctl(fd, TIOCMBIC, &rts);

  fd_ = fd;
  wakeRd_ = wakeFds[0];
  wakeWr_ = wakeFds[1];
  device_ = device;
  ready_.store(false);
  failed_.store(false);
  busy_.store(false);
  clearReq_.store(false);
  tuneReq_.store(-1);
  version_.store(0);
  pending_.store(0);
  {
    std::lock_guard<std::mutex> lk(mu_);
    queue_.clear();
    inFlight_ = 0;
    error_.clear();
  }
  run_.store(true);
  thread_ = std::thread(&WinKeyer::loop, this);
  return true;
}

void WinKeyer::wake() {
  if (wakeWr_ >= 0) {
    const char one = 1;
    ssize_t r = ::write(wakeWr_, &one, 1);
    (void)r;
  }
}

void WinKeyer::close() {
  if (run_.exchange(false)) {
    wake();
    if (thread_.joinable()) thread_.join();
  }
  busy_.store(false);
  ready_.store(false);
  for (int* w : {&wakeRd_, &wakeWr_}) {
    if (*w >= 0) ::close(*w);
    *w = -1;
  }
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

void WinKeyer::setSpeed(int wpm) {
  speedReq_.store(std::clamp(wpm, 5, 99));
  wake();
}

bool WinKeyer::sendText(const std::string& s) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (queue_.size() + s.size() > kMaxQueue) return false;
    queue_.insert(queue_.end(), s.begin(), s.end());
    pending_.store(queue_.size() + inFlight_);
  }
  if (!s.empty()) busy_.store(true);   // from now, not from when the thread has looked
  wake();
  return true;
}

void WinKeyer::clear() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    queue_.clear();
    pending_.store(inFlight_);
  }
  clearReq_.store(true);
  wake();
}

void WinKeyer::tune(bool on) {
  tuneReq_.store(on ? 1 : 0);
  wake();
}

void WinKeyer::loop() {
  std::string rx;

  auto fail = [&](const std::string& what) {
    setError("WinKeyer: " + what);
    failed_.store(true);
  };
  auto put = [&](const uint8_t* data, size_t n) {
    if (failed_.load()) return false;
    if (writeAll(fd_, data, n)) return true;
    fail("writing to " + device_ + " failed: " + std::strerror(errno));
    return false;
  };
  auto get = [&] {
    if (failed_.load()) return false;
    pollfd gone{fd_, POLLIN, 0};
    const bool polled = ::poll(&gone, 1, 0) > 0;
    bool hungUp = polled && (gone.revents & (POLLERR | POLLHUP | POLLNVAL));
    const size_t had = rx.size();
    if (!hungUp && readSome(fd_, rx)) {
      // Said to be readable and nothing to read is the end of the file: how macOS tells
      // that the other end of a pseudo-terminal has gone, where Linux hangs up.
      if (!(polled && (gone.revents & POLLIN) && rx.size() == had)) return true;
      hungUp = true;
    }
    if (hungUp) errno = EIO;
    fail("reading from " + device_ + " failed: " + std::strerror(errno));
    return false;
  };

  // Host open: the keyer answers with its version. What it may have written before (a
  // status byte from a session not closed) is not that: a version is below 0x80.
  for (int attempt = 0; attempt < kOpenTries && run_.load() && !failed_.load() && version_.load() == 0; ++attempt) {
    rx.clear();
    const uint8_t open[2] = {kAdmin, kHostOpen};
    if (!put(open, 2)) break;
    for (auto until = Clock::now() + Ms(kOpenWaitMs); run_.load() && Clock::now() < until && version_.load() == 0;) {
      int rem = static_cast<int>(std::chrono::duration_cast<Ms>(until - Clock::now()).count());
      if (rem > 0) waitEvent(fd_, wakeRd_, std::min(rem, 50));
      if (!get()) break;
      for (unsigned char b : rx)
        if (b > 0 && b < 0x80) { version_.store(b); break; }
      rx.clear();
    }
  }
  if (run_.load() && !failed_.load() && version_.load() == 0) fail("no keyer answered on " + device_);
  if (!failed_.load() && run_.load()) {
    const uint8_t mode[2] = {kSetMode, kModeSerialEcho};
    put(mode, 2);
  }
  ready_.store(true);

  struct Sent { char ch; Clock::time_point written, end; };   // `end` by the clock, as nearly as it can be told
  std::deque<Sent> flight;     // written to the keyer, not yet sent
  Clock::time_point nextFree = Clock::now();
  bool xoff = false, keyerBusy = false;
  int wpm = 0;                 // the speed the keyer has been given
  bool tuning = false;
  std::string echoed;

  auto sentOne = [&] {
    echoed.push_back(flight.front().ch);
    flight.pop_front();
    std::lock_guard<std::mutex> lk(mu_);
    if (inFlight_ > 0) --inFlight_;
    pending_.store(queue_.size() + inFlight_);
  };
  auto dropFlight = [&] {
    flight.clear();
    std::lock_guard<std::mutex> lk(mu_);
    inFlight_ = 0;
    pending_.store(queue_.size());
  };
  auto queueEmpty = [&] { std::lock_guard<std::mutex> lk(mu_); return queue_.empty(); };

  while (run_.load()) {
    if (!get()) rx.clear();
    if (failed_.load()) {
      // Nothing more can be sent: what waits must not hold a transmission open.
      dropFlight();
      {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.clear();
        pending_.store(0);
      }
      clearReq_.store(false);
      busy_.store(false);
      waitEvent(-1, wakeRd_, -1);
      continue;
    }

    auto now = Clock::now();
    for (unsigned char b : rx) {
      if ((b & 0xC0) == 0xC0) {
        // Host open leaves the keyer in its WK1 mode, where bit 3 is the key held down
        // for Tune (in WK2 mode it would mark a pushbutton byte: that mode is not asked for).
        xoff = b & kXoff;
        keyerBusy = b & kBusy;
        if (b & kBreakIn) {
          // The paddle has taken over: the keyer has dropped its buffer.
          dropFlight();
          std::lock_guard<std::mutex> lk(mu_);
          queue_.clear();
          pending_.store(0);
        } else if (!keyerBusy) {
          while (!flight.empty() && now - flight.front().written >= Ms(kIdleSettleMs)) sentOne();
        }
      } else if ((b & 0xC0) == 0x80) {
        // The speed pot: the speed is the one set from here.
      } else if (!flight.empty()) {
        sentOne();                              // an echo: the next character has gone out
      }
    }
    rx.clear();

    if (clearReq_.exchange(false)) {
      put(&kClear, 1);
      dropFlight();
      tuning = false;
      xoff = keyerBusy = false;
      nextFree = now;
    }
    if (int w = speedReq_.load(); w != wpm && w > 0) {
      const uint8_t cmd[2] = {kSetSpeed, static_cast<uint8_t>(w)};
      if (put(cmd, 2)) wpm = w;
    }
    if (int t = tuneReq_.exchange(-1); t >= 0 && (t == 1) != tuning) {
      const uint8_t cmd[2] = {kKeyImmediate, static_cast<uint8_t>(t)};
      if (put(cmd, 2)) tuning = t == 1;
    }

    if (!xoff && !tuning && flight.size() < kWindow) {
      std::string out;
      {
        std::lock_guard<std::mutex> lk(mu_);
        while (flight.size() + out.size() < kWindow && !queue_.empty()) {
          out.push_back(queue_.front());
          queue_.pop_front();
          ++inFlight_;
        }
      }
      if (!out.empty() && put(reinterpret_cast<const uint8_t*>(out.data()), out.size())) {
        auto t = Clock::now();
        bool afterChar = !flight.empty() && flight.back().ch != ' ';
        for (char c : out) {
          // A prosign the Morse table here does not have is given a long character's time.
          double sec = c == ' ' ? (afterChar ? 4 : 7) * 1.2 / (wpm > 0 ? wpm : 20) : morseSeconds(std::string(1, c), wpm);
          if (sec <= 0) sec = 16 * 1.2 / (wpm > 0 ? wpm : 20);
          afterChar = c != ' ';
          nextFree = std::max(nextFree, t) + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(sec));
          flight.push_back({c, t, nextFree});
        }
      }
    }

    // Characters the keyer has not reported and that are long overdue.
    now = Clock::now();
    while (!flight.empty() && now >= flight.front().end + Ms(kEchoGraceMs)) sentOne();
    if (!echoed.empty()) {
      if (onCharsSent) onCharsSent(echoed);
      echoed.clear();
    }

    const bool idle = flight.empty() && queueEmpty();
    // Sending the last character is over when the keyer says so, or when it is overdue.
    busy_.store(!idle || tuning || (keyerBusy && now < nextFree + Ms(kEchoGraceMs)));

    int waitMs = -1;
    if (!flight.empty()) {
      auto diff = std::chrono::duration_cast<Ms>(flight.front().end + Ms(kEchoGraceMs) - now).count() + 1;
      waitMs = static_cast<int>(std::clamp<long long>(diff, 1, 50));
    } else if (busy_.load() && !tuning) {
      waitMs = 50;
    }
    waitEvent(fd_, wakeRd_, waitMs);
  }

  // Closed: the keyer must not go on with what it has, and returns to its own settings.
  if (!failed_.load()) {
    const uint8_t bye[3] = {kClear, kAdmin, kHostClose};
    writeAll(fd_, bye, version_.load() ? 3 : 1);
    ::tcdrain(fd_);
  }
  dropFlight();
  busy_.store(false);
}

}  // namespace gtty
