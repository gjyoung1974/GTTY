#define _DEFAULT_SOURCE
#include "core/rig/tinyfsk_keyer.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <optional>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace gtty {

namespace {

using Clock = std::chrono::steady_clock;
using Ms = std::chrono::milliseconds;

// An Arduino resets when its port is opened and sits in its boot loader for one to two
// seconds, deaf to what is written to it. The firmware then prints its settings and "cmd:".
// This long is waited for that; an adapter that does not reset says nothing, and is asked.
constexpr int kBootWaitMs = 2500;
// A '~' command is answered with the menu and the settings, some 300 bytes at 9600 baud.
constexpr int kReplyWaitMs = 1200;
// Characters written ahead of the one the adapter is sending. The firmware's serial buffer
// holds 63 and is not read for the 150 ms the adapter takes to key PTT.
constexpr size_t kWindow = 32;
constexpr int kPttLeadMs = 150;      // the firmware's: PTT on to the first start bit
// With an adapter that answers, a character it has not reported this long after it was
// due is taken as sent, and a transmission as over: one lost byte must not hold PTT.
constexpr int kEchoGraceMs = 1000;
constexpr int kEndGraceMs = 1500;
constexpr int kAbortWaitMs = 200;    // the adapter's answer to an abort: its 25 ms PTT tail and six bytes
constexpr int kSilentEndMs = 60;     // an adapter that says nothing: its 25 ms PTT tail and a margin

bool writeAll(int fd, const void* data, size_t len) {
  const auto* p = static_cast<const uint8_t*>(data);
  size_t off = 0;
  auto until = Clock::now() + Ms(1000);
  while (off < len) {
    ssize_t n = ::write(fd, p + off, len - off);
    if (n > 0) {
      off += static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && Clock::now() < until) {
      std::this_thread::sleep_for(Ms(1));
      continue;
    }
    return false;
  }
  return true;
}

// What the adapter has written, added to `out`. False when the port has failed.
bool readSome(int fd, std::string& out) {
  for (;;) {
    char buf[256];
    ssize_t n = ::read(fd, buf, sizeof buf);
    if (n > 0) {
      out.append(buf, static_cast<size_t>(n));
      continue;
    }
    if (n == 0) return true;
    if (errno == EINTR) continue;
    return errno == EAGAIN || errno == EWOULDBLOCK;
  }
}

void waitReadable(int fd, int ms) {
  pollfd p{fd, POLLIN, 0};
  ::poll(&p, 1, ms);
}

char baudConfigChar(double baud) {
  int b = static_cast<int>(baud);
  if (b == 45 || b == 46) return '4';
  if (b == 50) return '5';
  if (b == 75) return '7';
  return 0;
}

double baudOf(char configChar) {
  return configChar == '5' ? 50.0 : configChar == '7' ? 75.0 : 45.45;
}

// The settings in the adapter's answer to a '~' command, once all of it has arrived:
//   Current configuration:
//      Speed (baud):  45.45
//      Polarity        mark = logical LOW
struct AdapterConfig { double baud; bool markHigh; };
std::optional<AdapterConfig> parseConfig(const std::string& rx) {
  size_t at = rx.rfind("Current configuration");
  if (at == std::string::npos) return std::nullopt;
  size_t speed = rx.find("Speed (baud):", at);
  if (speed == std::string::npos) return std::nullopt;
  size_t level = rx.find("logical ", speed);
  if (level == std::string::npos) return std::nullopt;
  level += 8;
  bool high = rx.compare(level, 4, "HIGH") == 0;
  if (!high && rx.compare(level, 3, "LOW") != 0) return std::nullopt;
  return AdapterConfig{std::atof(rx.c_str() + speed + 13), high};
}

// How many Baudot codes the firmware sends for each character: the character, and the
// shift it puts before a letter after figures, a figure after letters, and (for receivers
// that unshift on space) a figure after a space.
struct ShiftModel {
  enum { Unknown, Letters, Figures } shift = Unknown;
  bool afterSpace = false;
  int codes(char c) {
    bool letter = c >= 'A' && c <= 'Z';
    bool figure = !letter && c != '\r' && c != '\n' && c != ' ';
    int n = 1;
    if (letter && shift != Letters) { ++n; shift = Letters; }
    else if (figure && shift != Figures) { ++n; shift = Figures; }
    else if (figure && afterSpace) ++n;
    afterSpace = c == ' ';
    return n;
  }
};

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
    err = device + ": " + std::strerror(errno);
    return false;
  }

  if (!configurePort(fd, err)) {
    err = device + ": " + err;
    ::close(fd);
    return false;
  }

  // Opening the port raises DTR, which resets an Arduino; some adapters want it held.
  int dtr = TIOCM_DTR;
  ::ioctl(fd, TIOCMBIS, &dtr);

  fd_ = fd;
  device_ = device;
  abortReq_.store(false);
  active_.store(false);
  flush_.store(false);
  busy_.store(false);
  ready_.store(false);
  failed_.store(false);
  {
    std::lock_guard<std::mutex> lk(mu_);
    queue_.clear();
    inFlight_ = 0;
    error_.clear();
  }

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
  flush_.store(false);
  busy_.store(false);
  ready_.store(false);
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

void TinyFskKeyer::loop() {
  std::string rx;              // what the adapter has written and nobody has looked at
  bool talks = false;          // the adapter has answered something
  double adapterBaud = 45.45;  // the speed it sends at

  auto fail = [&](const char* what) {
    setError(std::string("TinyFSK: ") + what + " " + device_ + " failed: " + std::strerror(errno));
    failed_.store(true);
  };
  auto put = [&](const char* data, size_t n) {
    if (failed_.load()) return false;
    if (writeAll(fd_, data, n)) return true;
    fail("writing to");
    return false;
  };
  auto get = [&] {
    if (failed_.load()) return false;
    // A port that has gone (the adapter unplugged) reads as empty, and hangs up.
    pollfd gone{fd_, 0, 0};
    bool hungUp = ::poll(&gone, 1, 0) > 0 && (gone.revents & (POLLERR | POLLHUP | POLLNVAL));
    if (hungUp) errno = EIO;
    if (!hungUp && readSome(fd_, rx)) return true;
    fail("reading from");
    return false;
  };

  // A '~' command, and the settings the adapter reports in answer to it.
  auto command = [&](char c, int waitMs = kReplyWaitMs) -> std::optional<AdapterConfig> {
    rx.clear();
    const char cmd[2] = {'~', c};
    if (!put(cmd, 2)) return std::nullopt;
    auto until = Clock::now() + Ms(waitMs);
    while (run_.load() && Clock::now() < until) {
      waitReadable(fd_, 20);
      if (!get()) return std::nullopt;
      if (auto cfg = parseConfig(rx)) {
        talks = true;
        return cfg;
      }
    }
    return std::nullopt;
  };

  // The speed and polarity asked for, if the adapter does not have them already.
  auto sync = [&] {
    char wantBaud = baudConfigChar(reqBaud_.load());   // 0: a speed the adapter does not have
    bool wantHigh = !reqInvert_.load();
    if (wantBaud) adapterBaud = baudOf(wantBaud);
    for (int attempt = 0; attempt < 2 && run_.load() && !failed_.load(); ++attempt) {
      auto cfg = command('?');
      if (!cfg) {
        // It reports nothing: tell it, give it the time to write the change to its EEPROM,
        // and take it that it heard.
        if (wantBaud) command(wantBaud, 400);
        command(wantHigh ? '0' : '1', 400);
        return;
      }
      bool baudOk = !wantBaud || baudConfigChar(cfg->baud) == wantBaud;
      if (!wantBaud) adapterBaud = cfg->baud > 0 ? cfg->baud : 45.45;
      if (baudOk && cfg->markHigh == wantHigh) return;
      if (!baudOk) command(wantBaud);
      if (cfg->markHigh != wantHigh) command(wantHigh ? '0' : '1');
    }
    if (run_.load() && !failed_.load()) {
      auto cfg = command('?');
      bool ok = cfg && (!wantBaud || baudConfigChar(cfg->baud) == wantBaud) && cfg->markHigh == wantHigh;
      if (!ok) setError("TinyFSK: the adapter on " + device_ + " did not take the speed and polarity settings");
    }
  };

  // The adapter starting up, if opening the port has reset it.
  for (auto until = Clock::now() + Ms(kBootWaitMs); run_.load() && Clock::now() < until;) {
    waitReadable(fd_, 20);
    if (!get()) break;
    if (rx.find("cmd:") != std::string::npos) {
      talks = true;
      break;
    }
  }
  rx.clear();

  // One transmission: from '[' to the adapter's "cmd:".
  struct Sent { char ch; Clock::time_point start, end; };   // by the clock, as nearly as it can be told
  std::deque<Sent> flight;     // written to the adapter, not yet started
  bool txOpen = false;
  bool ending = false;         // ']' has been written
  bool sawEnd = false;
  size_t started = 0, echoes = 0;
  Clock::time_point nextFree, endWritten;
  ShiftModel shifts;
  std::string tail;            // the last of what the adapter wrote that was not an echo

  auto startedOne = [&] {
    char c = flight.front().ch;
    flight.pop_front();
    ++started;
    { std::lock_guard<std::mutex> lk(mu_); if (inFlight_ > 0) --inFlight_; }
    if (onCharSent) onCharSent(c);
  };
  auto dropFlight = [&] {
    flight.clear();
    std::lock_guard<std::mutex> lk(mu_);
    inFlight_ = 0;
  };
  auto queueEmpty = [&] { std::lock_guard<std::mutex> lk(mu_); return queue_.empty(); };

  int lastVersion = -1;
  while (run_.load()) {
    if (!get()) rx.clear();
    if (failed_.load()) {
      // Nothing more can be sent: what waits must not hold a transmission open.
      abortReq_.store(false);
      dropFlight();
      { std::lock_guard<std::mutex> lk(mu_); queue_.clear(); }
      txOpen = ending = false;
      busy_.store(false);
      ready_.store(true);
      std::this_thread::sleep_for(Ms(20));
      continue;
    }

    if (abortReq_.exchange(false)) {
      static constexpr char kAbort = '\\';
      rx.clear();
      if (txOpen && put(&kAbort, 1) && talks) {
        // The adapter answers the abort with "cmd:" as well. It is waited for here, so
        // that it is not taken for the end of the transmission that comes next.
        for (auto until = Clock::now() + Ms(kAbortWaitMs);
             run_.load() && Clock::now() < until && rx.find("cmd:") == std::string::npos;) {
          waitReadable(fd_, 5);
          if (!get()) break;
        }
      }
      dropFlight();
      txOpen = ending = false;
      rx.clear();
      continue;
    }

    if (txOpen) {
      // The adapter writes back each character as it starts it, and "cmd:" at the end.
      for (char b : rx) {
        if (echoes < started) {
          talks = true;
          ++echoes;            // of a character the clock had already counted
        } else if (!flight.empty() && b == flight.front().ch) {
          talks = true;
          ++echoes;
          startedOne();
        } else {
          tail.push_back(b);
          if (tail.size() > 8) tail.erase(0, tail.size() - 8);
          if (ending && tail.find("cmd:") != std::string::npos) sawEnd = true;
        }
      }
    }
    rx.clear();

    auto now = Clock::now();
    if (!txOpen) {
      int version = paramsVersion_.load();
      if (version != lastVersion) {
        lastVersion = version;
        sync();
        ready_.store(true);
        continue;
      }
      bool want = active_.load() || (flush_.load() && !queueEmpty());
      if (!want) {
        if (!active_.load()) flush_.store(false);
        busy_.store(false);
        waitReadable(fd_, 10);
        continue;
      }
      busy_.store(true);
      static constexpr char kStart = '[';
      if (!put(&kStart, 1)) continue;
      txOpen = true;
      ending = sawEnd = false;
      started = echoes = 0;
      shifts = {};
      tail.clear();
      nextFree = now + Ms(kPttLeadMs);
    }

    if (!ending) {
      while (flight.size() < kWindow && !abortReq_.load()) {
        char c;
        {
          std::lock_guard<std::mutex> lk(mu_);
          if (queue_.empty()) break;
          c = queue_.front();
          queue_.pop_front();
          ++inFlight_;
        }
        if (!put(&c, 1)) break;
        auto start = std::max(nextFree, Clock::now());
        // A code: a start bit, five data bits, a stop bit and a half.
        nextFree = start + std::chrono::duration_cast<Clock::duration>(
                               std::chrono::duration<double>(shifts.codes(c) * 7.5 / adapterBaud));
        flight.push_back({c, start, nextFree});
      }
      if (!active_.load() && queueEmpty() && !abortReq_.load() && !failed_.load()) {
        static constexpr char kEnd = ']';
        if (put(&kEnd, 1)) {
          ending = true;
          sawEnd = false;
          tail.clear();
          endWritten = Clock::now();
        }
      }
    }

    // Characters the adapter has not reported: by the clock if it reports nothing, and
    // given up on if it does and this one is long overdue.
    now = Clock::now();
    while (!flight.empty() &&
           now >= (talks ? flight.front().end + Ms(kEchoGraceMs) : flight.front().start))
      startedOne();

    if (ending && flight.empty() &&
        (sawEnd || now >= std::max(nextFree, endWritten) + Ms(talks ? kEndGraceMs : kSilentEndMs))) {
      txOpen = ending = false;
      continue;
    }
    waitReadable(fd_, 5);
  }

  // Closed while transmitting: the adapter must not go on with what it has buffered.
  if (txOpen && !failed_.load()) {
    static constexpr char kAbort = '\\';
    writeAll(fd_, &kAbort, 1);
    ::tcdrain(fd_);
  }
  dropFlight();
  busy_.store(false);
}

}  // namespace gtty
