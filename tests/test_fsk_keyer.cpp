// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The FSK keyer's UART method on a pseudo-terminal: the codes written to the port, in
// order, with LTRS filling the gaps while keying, and no faster than the UART would send
// them. A pty takes any baud rate and keeps no time: like a USB adapter it takes all that
// is written at once, so the keyer has to keep time itself (issue #111). It has no DTR or
// RTS for the bit-banged methods. An FTDI port, which cannot send the frame, is refused.
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/rig/fsk_keyer.h"
#include "check.h"

using namespace gtty;

namespace {
// What arrives on the master within `ms`, or until `want` bytes are there.
std::vector<uint8_t> readFor(int fd, int ms, size_t want = SIZE_MAX) {
  std::vector<uint8_t> got;
  auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (got.size() < want) {
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
    if (left <= 0) break;
    pollfd p{fd, POLLIN, 0};
    if (poll(&p, 1, static_cast<int>(left)) <= 0) break;
    uint8_t buf[256];
    ssize_t n = read(fd, buf, sizeof buf);
    if (n <= 0) break;
    got.insert(got.end(), buf, buf + n);
  }
  return got;
}

// What arrives until `last` does, or for `ms` at most: for something that is due but
// whose moment depends on how fast the machine is (the riscv64 tests run under emulation).
// One read can bring more than `last`: a diddle sent after it is in what is returned.
std::vector<uint8_t> readUntil(int fd, int ms, uint8_t last) {
  std::vector<uint8_t> got;
  auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::find(got.begin(), got.end(), last) == got.end()) {
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
    if (left <= 0) break;
    auto more = readFor(fd, static_cast<int>(left), 1);
    if (more.empty()) break;
    got.insert(got.end(), more.begin(), more.end());
  }
  return got;
}
}  // namespace

int main() {
  FskKeyer none;
  std::string err;
  CHECK(!none.open("/dev/gtty-no-such-port", FskKeyer::Method::Uart, RttyParams{}, false, err));
  CHECK(err.find("/dev/gtty-no-such-port") != std::string::npos);
  CHECK(!none.isOpen());
  CHECK(!none.active());
  none.close();                            // closing what is not open is harmless

  CHECK(FskKeyer::portDriver("/dev/gtty-no-such-port").empty());
#if defined(__linux__)
  CHECK(FskKeyer::uartCannotSendBaudot("ftdi_sio"));
#endif
  CHECK(!FskKeyer::uartCannotSendBaudot("cp210x"));
  CHECK(!FskKeyer::uartCannotSendBaudot(""));

  int master = posix_openpt(O_RDWR | O_NOCTTY);
  if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0) {
    std::printf("SKIP: no pseudo-terminal\n");
    TEST_MAIN_END();
  }
  const std::string slave = ptsname(master);

  {
    FskKeyer k;
    err.clear();
    RttyParams quick;                      // 25 characters a second: the test need not take long
    quick.baud = 200;
    if (!k.open(slave, FskKeyer::Method::Uart, quick, false, err)) {
      // A kernel whose ptys refuse the serial settings: nothing to test on.
      std::printf("SKIP: pty does not take the UART settings (%s)\n", err.c_str());
      close(master);
      TEST_MAIN_END();
    }
    CHECK(k.isOpen());
    std::mutex mu;
    std::vector<uint8_t> sent;
    k.onCodeSent = [&](uint8_t c) { std::lock_guard<std::mutex> lk(mu); sent.push_back(c); };

    // Not keying: nothing goes out by itself.
    CHECK(readFor(master, 150).empty());

    // Codes queued go out in order, five bits each.
    const std::vector<uint8_t> codes = {0x1f, 0x0e, 0x18, 0x04, 0x03, 0x1b, 0x17};
    k.setDiddle(false);
    k.start();
    CHECK(k.active());
    for (uint8_t c : codes) CHECK(k.sendCode(c));
    auto got = readFor(master, 2000, codes.size());
    CHECK(got == codes);
    for (int i = 0; i < 200 && (k.pending() > 0 || k.busy()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK_EQ(k.pending(), size_t{0});
    CHECK(!k.busy());
    { std::lock_guard<std::mutex> lk(mu); CHECK(sent == codes); }
    CHECK(readFor(master, 150).empty());   // diddle off: idle is silence on the line

    // At the rate of the line, though the port takes everything at once: six characters
    // at 50 baud (160 ms each, the keyer one ahead of the UART) arrive over 640 ms, and
    // the keyer is busy until the last has been sent, 960 ms after the first went out.
    // A keyer that goes by the port's queue alone is done in a few milliseconds, and the
    // transmitter then drops PTT with the text still to come.
    {
      using Clock = std::chrono::steady_clock;
      RttyParams p50;
      p50.baud = 50;
      k.setParams(p50);
      std::this_thread::sleep_for(std::chrono::milliseconds(100));   // the thread takes the new rate
      const auto ms = [](Clock::duration d) { return std::chrono::duration_cast<std::chrono::milliseconds>(d).count(); };
      const auto t0 = Clock::now();
      for (uint8_t c : {0x01, 0x02, 0x03, 0x04, 0x05, 0x06}) CHECK(k.sendCode(c));
      got = readFor(master, 5000, 6);
      const auto arrived = ms(Clock::now() - t0);
      CHECK_EQ(got.size(), size_t{6});
      CHECK(arrived >= 560);
      CHECK(k.busy());                     // the last character is still on the line
      for (int i = 0; i < 1000 && (k.pending() > 0 || k.busy()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
      CHECK(!k.busy());
      CHECK(ms(Clock::now() - t0) >= 880);
      k.setParams(quick);
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    // The upper three bits never reach the port.
    CHECK(k.sendCode(0xe5));
    got = readFor(master, 1000, 1);
    CHECK(got.size() == 1 && got[0] == 0x05);

    // Diddle: LTRS for as long as there is nothing else, and not counted as work to finish.
    k.setDiddle(true);
    got = readFor(master, 300);
    CHECK(got.size() > 3);
    for (uint8_t c : got) CHECK_EQ(static_cast<int>(c), 0x1f);
    CHECK(!k.busy());
    // Text goes out between the diddles, whole and in order.
    for (uint8_t c : {uint8_t{0x01}, uint8_t{0x02}, uint8_t{0x03}}) k.sendCode(c);
    got = readUntil(master, 3000, 0x03);
    std::vector<uint8_t> text;
    for (uint8_t c : got) if (c != 0x1f) text.push_back(c);
    CHECK(text == std::vector<uint8_t>({0x01, 0x02, 0x03}));

    // Stopped: the line goes quiet; what is still queued is sent first.
    k.sendCode(0x0a);
    k.stop();
    CHECK(!k.active());
    // The keyer thread may have sent the code and gone on to a diddle before stop() was
    // called (it does under emulation): one LTRS after the code is not a line still keyed.
    got = readUntil(master, 3000, 0x0a);
    auto rest = readFor(master, 150);
    got.insert(got.end(), rest.begin(), rest.end());
    auto lf = std::find(got.begin(), got.end(), uint8_t{0x0a});
    CHECK(lf != got.end());
    if (lf != got.end()) {
      CHECK(got.end() - lf <= 2);
      for (auto it = lf + 1; it != got.end(); ++it) CHECK_EQ(static_cast<int>(*it), 0x1f);
    }
    CHECK(readFor(master, 150).empty());

    // A queue cleared is not sent.
    k.setDiddle(false);
    for (int i = 0; i < 50; ++i) k.sendCode(0x15);
    k.clearQueue();
    got = readFor(master, 200);
    CHECK(got.size() <= 2);                // at most what the thread had already taken
    CHECK_EQ(k.pending(), size_t{0});

    // New parameters while open are taken without losing the port.
    RttyParams p75;
    p75.baud = 75;
    k.setParams(p75);
    k.start();
    k.sendCode(0x11);
    got = readFor(master, 1000, 1);
    CHECK(got.size() == 1 && got[0] == 0x11);
    k.close();
    CHECK(!k.isOpen());
    CHECK(!k.active());
  }
  // The bit-banged methods open a pty too (there is no line to move, and nothing is
  // written to the port): they run through the codes and report them.
  {
    FskKeyer k;
    err.clear();
    RttyParams fast;
    fast.baud = 100;
    if (k.open(slave, FskKeyer::Method::Dtr, fast, false, err)) {
      std::mutex mu;
      std::vector<uint8_t> sent;
      k.onCodeSent = [&](uint8_t c) { std::lock_guard<std::mutex> lk(mu); sent.push_back(c); };
      k.setDiddle(false);
      k.start();
      k.sendCode(0x0e);
      k.sendCode(0x18);
      for (int i = 0; i < 400 && (k.pending() > 0 || k.busy()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      { std::lock_guard<std::mutex> lk(mu); CHECK(sent == std::vector<uint8_t>({0x0e, 0x18})); }
      CHECK(readFor(master, 50).empty());  // keying is on the line, not in the data
      k.close();
    }
  }
#if defined(__linux__)
  // An FTDI port, as sysfs would show it: /sys/class/tty/<name>/device/driver is a link
  // to the driver. Its UART sends eight data bits when asked for five, and not at 45 baud
  // (issue #111).
  {
    char dir[] = "/tmp/gtty-sysfs-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    const std::string root = dir, name = slave.substr(slave.rfind('/') + 1);
    const std::string cls = root + "/class", tty = cls + "/tty", port = tty + "/" + name, dev = port + "/device";
    for (const std::string& d : {cls, tty, port, dev}) CHECK_EQ(mkdir(d.c_str(), 0700), 0);
    CHECK_EQ(symlink("../../../../bus/usb-serial/drivers/ftdi_sio", (dev + "/driver").c_str()), 0);
    CHECK(FskKeyer::portDriver(slave, root) == "ftdi_sio");
    CHECK(FskKeyer::portDriver(slave).empty());   // the real sysfs has no driver for a pty

    // The UART method is refused there, with the way out in the message; the others are not.
    FskKeyer::sysfsRoot() = root;
    FskKeyer k;
    err.clear();
    CHECK(!k.open(slave, FskKeyer::Method::Uart, RttyParams{}, false, err));
    CHECK(!k.isOpen());
    CHECK(err.find("FTDI") != std::string::npos);
    CHECK(err.find("DTR") != std::string::npos);
    err.clear();
    CHECK(k.open(slave, FskKeyer::Method::Dtr, RttyParams{}, false, err));
    CHECK(k.isOpen());
    k.close();
    FskKeyer::sysfsRoot() = "/sys";
    for (const std::string& f : {dev + "/driver"}) unlink(f.c_str());
    for (const std::string& d : {dev, port, tty, cls, root}) rmdir(d.c_str());
  }
#endif

  close(master);
  TEST_MAIN_END();
}
