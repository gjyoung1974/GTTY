#define _DEFAULT_SOURCE
#include "core/rig/tinyfsk_keyer.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace gtty {

namespace {

constexpr int kBootSettleMs = 250;
constexpr int kIdlePollMs = 10;

bool writeAll(int fd, const void* data, size_t len) {
  const auto* p = static_cast<const uint8_t*>(data);
  size_t off = 0;
  while (off < len) {
    ssize_t n = ::write(fd, p + off, len - off);
    if (n > 0) {
      off += static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      continue;
    }
    return false;
  }
  return true;
}

char baudConfigChar(int baud) {
  if (baud == 45 || baud == 46) return '4';
  if (baud == 50) return '5';
  if (baud == 75) return '7';
  return 0;
}

bool configurePort(int fd, std::string& err) {
  termios tio{};
  if (::tcgetattr(fd, &tio) != 0) {
    err = std::strerror(errno);
    return false;
  }

  ::cfmakeraw(&tio);
  tio.c_cflag &= ~static_cast<tcflag_t>(CSIZE | PARENB | CSTOPB | CRTSCTS);
  tio.c_cflag |= CS8 | CLOCAL | CREAD;
  tio.c_iflag &= ~static_cast<tcflag_t>(IXON | IXOFF | IXANY);
  tio.c_cc[VMIN] = 0;
  tio.c_cc[VTIME] = 0;

  if (::cfsetispeed(&tio, B9600) != 0 || ::cfsetospeed(&tio, B9600) != 0) {
    err = std::strerror(errno);
    return false;
  }

  if (::tcsetattr(fd, TCSANOW, &tio) != 0) {
    err = std::strerror(errno);
    return false;
  }
  return true;
}

}  // namespace

TinyFskKeyer::~TinyFskKeyer() { close(); }

bool TinyFskKeyer::open(const std::string& device, const RttyParams& p,
                        bool invert, std::string& err) {
  close();

  int fd = ::open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (fd < 0) {
    err = std::strerror(errno);
    return false;
  }

  if (!configurePort(fd, err)) {
    ::close(fd);
    return false;
  }

  // Assert DTR briefly for Arduino/CH340 adapters that reset on open, then
  // let the firmware finish booting before sending framing or config bytes.
  int dtr = TIOCM_DTR;
  ::ioctl(fd, TIOCMBIS, &dtr);
  std::this_thread::sleep_for(std::chrono::milliseconds(kBootSettleMs));
  ::tcflush(fd, TCIOFLUSH);

  fd_ = fd;
  syncedValid_ = false;
  syncedBaud_ = -1;
  syncedInvert_ = false;
  abortReq_.store(false);
  active_.store(false);
  busy_.store(false);
  queue_.clear();

  reqBaud_.store(p.baud);
  reqInvert_.store(invert);
  paramsVersion_.fetch_add(1);

  run_.store(true);
  thread_ = std::thread(&TinyFskKeyer::loop, this);
  return true;
}

void TinyFskKeyer::close() {
  if (run_.exchange(false)) {
    if (thread_.joinable()) thread_.join();
  }
  active_.store(false);
  busy_.store(false);
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  syncedValid_ = false;
}

void TinyFskKeyer::setParams(const RttyParams& p, bool invert) {
  reqBaud_.store(p.baud);
  reqInvert_.store(invert);
  paramsVersion_.fetch_add(1);
}

void TinyFskKeyer::start() {
  if (fd_ < 0) return;
  abortReq_.store(false);
  active_.store(true);
}

void TinyFskKeyer::stop() {
  active_.store(false);
}

void TinyFskKeyer::abort() {
  queue_.clear();
  abortReq_.store(true);
  active_.store(false);
}

void TinyFskKeyer::syncParamsLocked(int baud, bool invert) {
  if (fd_ < 0) return;

  std::string cmd;
  if (!syncedValid_ || baud != syncedBaud_) {
    char b = baudConfigChar(baud);
    if (b != 0) {
      cmd.push_back('~');
      cmd.push_back(b);
    }
  }
  if (!syncedValid_ || invert != syncedInvert_) {
    cmd.push_back('~');
    cmd.push_back(invert ? '1' : '0');
  }

  if (cmd.empty()) return;

  if (writeAll(fd_, cmd.data(), cmd.size())) {
    syncedValid_ = true;
    syncedBaud_ = baud;
    syncedInvert_ = invert;
  }
}

void TinyFskKeyer::loop() {
  bool txOpen = false;
  int lastVersion = -1;

  while (run_.load()) {
    int ver = paramsVersion_.load();
    if (ver != lastVersion) {
      syncParamsLocked(reqBaud_.load(), reqInvert_.load());
      lastVersion = ver;
    }

    if (abortReq_.exchange(false)) {
      if (txOpen) {
        static constexpr char kAbort = '\\';
        writeAll(fd_, &kAbort, 1);
        txOpen = false;
      }
      busy_.store(false);
      continue;
    }

    if (active_.load() && !txOpen) {
      syncParamsLocked(reqBaud_.load(), reqInvert_.load());
      static constexpr char kStart = '[';
      if (!writeAll(fd_, &kStart, 1)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(kIdlePollMs));
        continue;
      }
      txOpen = true;
      busy_.store(true);
    }

    uint8_t byte = 0;
    if (queue_.pop(&byte, 1) == 1) {
      if (!txOpen) {
        syncParamsLocked(reqBaud_.load(), reqInvert_.load());
        static constexpr char kStart = '[';
        if (!writeAll(fd_, &kStart, 1)) {
          std::this_thread::sleep_for(std::chrono::milliseconds(kIdlePollMs));
          continue;
        }
        txOpen = true;
        busy_.store(true);
      }

      if (writeAll(fd_, &byte, 1)) {
        if (onCharSent) onCharSent(static_cast<char>(byte));
      }
      continue;
    }

    if (txOpen && !active_.load()) {
      static constexpr char kEnd = ']';
      writeAll(fd_, &kEnd, 1);
      txOpen = false;
      busy_.store(false);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(kIdlePollMs));
  }

  if (txOpen && fd_ >= 0) {
    static constexpr char kEnd = ']';
    writeAll(fd_, &kEnd, 1);
  }
  busy_.store(false);
}

}  // namespace gtty
