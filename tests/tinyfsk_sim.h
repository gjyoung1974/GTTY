// A TinyFSK adapter on the master side of a pseudo-terminal: the serial side of the
// TinyFSK 1.1.0 firmware (K0SM), as its source has it. What matters to a program driving it
// is kept: one byte read each time round the loop from a serial buffer of 63, which
// overflows; the loop standing still while PTT is keyed (150 ms), while it drops (25 ms)
// and while the adapter prints; the send buffer and its one-byte counter; the shifts it
// adds; the echo of each character as it starts and "cmd:" at the end; the '~' commands
// and what they print; and, optionally, the boot loader that swallows what is written to
// an Arduino for a while after its port is opened.
//
// A pty has no speed, so everything written arrives at once: harder on the serial buffer
// than 9600 baud is. The adapter's own times are divided by `speedup`.
#pragma once
#include <fcntl.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

class TinyFskSim {
 public:
  struct Options {
    double speedup = 10;    // the adapter's clock runs this many times faster
    int bootMs = 100;       // real time in the boot loader, deaf, before the banner
    bool silent = false;    // prints nothing at all: no banner, no echo, no "cmd:"
  };
  // What the adapter did, for the test to read.
  struct Seen {
    std::string text;       // the characters it sent, as ASCII
    int codes = 0;          // Baudot codes keyed, shifts and idles included
    int idles = 0;          // of them, idles with nothing to send
    bool ptt = false;
    int keyed = 0;          // times PTT went on
    int aborts = 0;         // '\\' received
    int overflows = 0;      // bytes lost because the serial buffer was full
    int lostInBoot = 0;     // bytes written to it while it was in the boot loader
    int eepromWrites = 0;
    double baud = 45.45;
    bool markHigh = true;   // a blank EEPROM
    std::chrono::steady_clock::time_point pttOffAt{};
  };

  explicit TinyFskSim(Options o) : opt_(o) {}
  TinyFskSim() : TinyFskSim(Options{}) {}
  ~TinyFskSim() { close(); }

  // False where there are no pseudo-terminals.
  bool open() {
    master_ = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (master_ < 0 || grantpt(master_) != 0 || unlockpt(master_) != 0) return false;
    device_ = ptsname(master_);
    // Held open, and raw from the start: the line discipline would echo the banner back.
    slave_ = ::open(device_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (slave_ < 0) return false;
    termios tio{};
    tcgetattr(slave_, &tio);
    cfmakeraw(&tio);
    tcsetattr(slave_, TCSANOW, &tio);
    run_ = true;
    thread_ = std::thread([this] { loop(); });
    return true;
  }
  void close() {
    if (run_.exchange(false) && thread_.joinable()) thread_.join();
    if (slave_ >= 0) ::close(slave_);
    if (master_ >= 0) ::close(master_);
    slave_ = master_ = -1;
  }
  // The cable pulled: the port fails for whoever has it open.
  void unplug() { close(); }

  const std::string& device() const { return device_; }
  Seen seen() const { std::lock_guard<std::mutex> lk(mu_); return seen_; }

 private:
  using Clock = std::chrono::steady_clock;
  static constexpr uint8_t kLtrs = 0x1f, kFigs = 0x1b, kTxEnd = 0xff;

  Clock::duration scaled(double ms) const {
    return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double, std::milli>(ms / opt_.speedup));
  }
  // delay(): the loop stands still, and the serial buffer fills.
  void block(double ms) { blockedUntil_ = std::max(blockedUntil_, Clock::now()) + scaled(ms); }
  void print(const std::string& s) {
    if (opt_.silent) return;
    (void)!::write(master_, s.data(), s.size());
    block(s.size() * 1.04);   // 9600 baud
  }
  void printConfig() {
    char speed[32];
    std::snprintf(speed, sizeof speed, "%.2f", seen_.baud);
    print(std::string("\nTinyFSK 1.1.0\nCurrent configuration:\n   Speed (baud):  ") + speed +
          "\n   Polarity       " + (seen_.markHigh ? " mark = logical HIGH" : " mark = logical LOW") + "\n");
  }

  void setPtt(bool on) {
    if (on) {
      if (!seen_.ptt) ++seen_.keyed;
      seen_.ptt = true;
      block(150);
      nextCodeAt_ = blockedUntil_;
    } else {
      seen_.ptt = false;
      seen_.pttOffAt = Clock::now();
      block(25);
      shift_ = 0;
      print("\ncmd:\n");
    }
  }

  static bool letter(uint8_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
  static bool figure(uint8_t c) { return !letter(c) && c != 0 && c != '\n' && c != '\r' && c != ' '; }

  // getNextSendChar(): the next code to key, or kTxEnd.
  uint8_t nextCode() {
    if (bufBytes_ > 0) {
      uint8_t c = buf_[0];
      if (shift_ != kLtrs && letter(c)) return kLtrs;
      if (shift_ != kFigs && figure(c)) return kFigs;
      if (shift_ != kLtrs && figure(c) && lastWasSpace_) return kFigs;
      --bufBytes_;
      for (int i = 0; i < bufBytes_; ++i) buf_[i] = buf_[i + 1];
      seen_.text.push_back(static_cast<char>(c));
      if (!opt_.silent) (void)!::write(master_, &c, 1);   // echo
      return c == ' ' ? 0x04 : 0x00;   // only the space matters here
    }
    if (endWhenEmpty_) return kTxEnd;
    ++seen_.idles;
    return shift_ == 0 ? kLtrs : shift_;
  }

  void handle(uint8_t b) {
    if (configMode_) {
      configMode_ = false;
      switch (b) {
        case '0': seen_.markHigh = true; ++seen_.eepromWrites; break;
        case '1': seen_.markHigh = false; ++seen_.eepromWrites; break;
        case '4': seen_.baud = 45.45; ++seen_.eepromWrites; break;
        case '5': seen_.baud = 50; ++seen_.eepromWrites; break;
        case '7': seen_.baud = 75; ++seen_.eepromWrites; break;
        case '?': break;
        default: print("\nNot a recognized command. Exiting configuration mode.\n");
      }
      printConfig();
      return;
    }
    if (b == '\\') {
      ++seen_.aborts;
      setPtt(false);
      bufBytes_ = 0;
      endWhenEmpty_ = true;
    } else if (b == '[') {
      endWhenEmpty_ = false;
      setPtt(true);
    } else if (b == ']') {
      endWhenEmpty_ = true;
    } else if (b == '~') {
      configMode_ = true;
      print("\nEnter configuration command.  Valid commands are:\n"
            "   0    Set FSK polarity mark = HIGH\n   1    Set FSK polarity mark = LOW\n"
            "   4    Set 45.45 baud\n   5    Set 50.0 baud\n   7    Set 75.0 baud\n"
            "\n   ?    Show current configuration\n");
    } else {
      // addToSendBuffer(): the count is a byte, so "< 500" always holds and it wraps at 256.
      ++bufBytes_;
      buf_[static_cast<uint8_t>(bufBytes_ - 1)] = b;
    }
  }

  void loop() {
    auto bootEnd = Clock::now() + std::chrono::milliseconds(opt_.bootMs);
    bool booting = true;
    while (run_) {
      uint8_t in[256];
      ssize_t n = ::read(master_, in, sizeof in);
      {
      std::lock_guard<std::mutex> lk(mu_);
      for (ssize_t i = 0; i < n; ++i) {
        if (booting) ++seen_.lostInBoot;
        else if (fifo_.size() < 63) fifo_.push_back(in[i]);
        else ++seen_.overflows;
      }
      auto now = Clock::now();
      if (booting && now >= bootEnd) {
        booting = false;
        printConfig();
        print("\ncmd:\n");
      }
      if (!booting && now >= blockedUntil_) {
        if (!fifo_.empty()) {
          uint8_t b = fifo_.front();
          fifo_.pop_front();
          handle(b);
        }
        if (seen_.ptt && Clock::now() >= blockedUntil_ && now >= nextCodeAt_) {
          uint8_t code = nextCode();
          if (code == kTxEnd) {
            setPtt(false);
          } else {
            ++seen_.codes;
            if (code == kLtrs || code == kFigs) shift_ = code;
            lastWasSpace_ = code == 0x04;
            nextCodeAt_ = std::max(nextCodeAt_, now) + scaled(7.5 / seen_.baud * 1000.0);
          }
        }
      }
      }
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
  }

  Options opt_;
  int master_ = -1, slave_ = -1;
  std::string device_;
  std::thread thread_;
  std::atomic<bool> run_{false};
  mutable std::mutex mu_;
  Seen seen_;                     // mu_, as is all below
  std::deque<uint8_t> fifo_;      // the serial buffer
  Clock::time_point blockedUntil_{}, nextCodeAt_{};
  uint8_t buf_[500] = {};         // the send buffer
  uint8_t bufBytes_ = 0;
  uint8_t shift_ = 0;             // 0: unknown
  bool lastWasSpace_ = false;
  bool endWhenEmpty_ = true;
  bool configMode_ = false;
};
