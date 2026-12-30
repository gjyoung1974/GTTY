// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The UDP broadcasts of N1MM Logger+ ("External UDP broadcasts"), sent by gtty so that
// what listens for N1MM hears gtty: score boards, logbooks that take contacts from N1MM,
// station displays. One XML document per datagram, UTF-8, to port 12060 by custom.
//
//   contactinfo  each QSO as it is logged
//   RadioInfo    frequency, mode and transmit state: when one changes, and every 10 s
//   AppInfo      who is sending and in which contest: at the start and when it changes
//
// The country prefix, the continent, the points and the multiplier flags come from the
// country file and the scoring (core/log/cty.h, scoring.h). Without a country file, or in
// a contest gtty does not score, they go out as N1MM sends them for a QSO that counts
// for nothing: empty, or 0.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/log/logbook.h"

namespace gtty {

struct N1mmStation {
  std::string myCall;
  std::string opCall;        // blank: myCall
  std::string stationName;   // the computer's name; N1MM sends at most 15 characters
  std::string contest;       // the Cabrillo name of the contest, blank for none
  std::string sentExchange;  // the sent exchange as set up ("05 CA", "#")
  std::string database;      // the logbook's file name, for AppInfo
};

struct N1mmRadio {
  double rxHz = 0, txHz = 0;
  std::string mode = "RTTY";
  bool transmitting = false;
  bool connected = false;    // a rig is under CAT control
  bool running = false;      // calling CQ (Auto CQ) and not searching
};

// What the country file and the scoring say of a QSO; as it stands, nothing is known.
struct N1mmScore {
  std::string countryPrefix;   // the entity's primary prefix: "DL"
  std::string continent;       // "EU"
  int zone = 0;                // the CQ zone, when the exchange has none
  int points = 0;
  bool mult[3] = {};           // a new multiplier of the contest's first, second or third kind
};

namespace n1mm {

// The pure encoders (testable without sockets).
std::string contactInfo(const Qso& q, const N1mmStation& st, int serial, const N1mmScore& score = {});
std::string radioInfo(const N1mmRadio& r, const N1mmStation& st);
std::string appInfo(const N1mmStation& st);

// "14" for 20 m, "3.5" for 80 m: the band in MHz as N1MM writes it. From the frequency,
// else from the band's name; "" when neither says.
std::string band(double freqHz, const std::string& bandName);
// A frequency in N1MM's unit of 10 Hz.
long long tensOfHz(double hz);
// The 32 hex characters by which N1MM's listeners tell one contact from another: the
// same for the same QSO each time.
std::string contactId(const Qso& q, const std::string& myCall);
std::string xmlEscape(const std::string& s);

}  // namespace n1mm

// Sends datagrams to one address: a host, a multicast group or a subnet's broadcast
// address (192.168.1.255).
class N1mmUdpSender {
 public:
  N1mmUdpSender() = default;
  ~N1mmUdpSender();
  N1mmUdpSender(const N1mmUdpSender&) = delete;
  N1mmUdpSender& operator=(const N1mmUdpSender&) = delete;

  bool open(const std::string& host, uint16_t port, std::string& err);
  void close();
  bool isOpen() const { return fd_ >= 0; }
  bool send(const std::string& document);

 private:
  int fd_ = -1;
  std::vector<uint8_t> dest_;  // sockaddr storage
};

}  // namespace gtty
