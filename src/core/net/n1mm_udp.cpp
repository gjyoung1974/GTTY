// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "core/net/n1mm_udp.h"

#include "core/log/contest.h"
#include "core/net/socket_compat.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gtty {

namespace n1mm {

namespace {

const char* const kDeclaration = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";

std::string upperOf(const std::string& s) {
  std::string out = s;
  for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

void element(std::string& out, const char* name, const std::string& value) {
  out += "\t<";
  out += name;
  out += '>';
  out += xmlEscape(value);
  out += "</";
  out += name;
  out += ">\n";
}

std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> v;
  std::string cur;
  for (char c : s) {
    if (c == ' ' || c == '\t') { if (!cur.empty()) { v.push_back(cur); cur.clear(); } }
    else cur += c;
  }
  if (!cur.empty()) v.push_back(cur);
  return v;
}

bool allDigits(const std::string& s) {
  if (s.empty()) return false;
  for (char c : s) if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  return true;
}

uint64_t fnv1a(const std::string& s, uint64_t h) {
  for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
  return h;
}

std::string stationName(const N1mmStation& st) { return upperOf(st.stationName).substr(0, 15); }

}  // namespace

std::string xmlEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default:
        // Control characters have no place in XML 1.0; a tab or a line end becomes a space.
        if (static_cast<unsigned char>(c) < 0x20) out += ' ';
        else out += c;
    }
  }
  return out;
}

long long tensOfHz(double hz) { return hz > 0 ? std::llround(hz / 10.0) : 0; }

std::string band(double freqHz, const std::string& bandName) {
  struct B { double lo, hi; const char* name; const char* mhz; };
  static const B bands[] = {
      {1800, 2000, "160m", "1.8"},   {3500, 4000, "80m", "3.5"},    {5250, 5450, "60m", "5"},
      {7000, 7300, "40m", "7"},      {10100, 10150, "30m", "10"},   {14000, 14350, "20m", "14"},
      {18068, 18168, "17m", "18"},   {21000, 21450, "15m", "21"},   {24890, 24990, "12m", "24"},
      {28000, 29700, "10m", "28"},   {50000, 54000, "6m", "50"},    {144000, 148000, "2m", "144"},
      {420000, 450000, "70cm", "420"}};
  const double khz = freqHz / 1000.0;
  for (const B& b : bands) if (freqHz > 0 && khz >= b.lo && khz <= b.hi) return b.mhz;
  for (const B& b : bands) if (bandName == b.name) return b.mhz;
  return "";
}

std::string contactId(const Qso& q, const std::string& myCall) {
  const std::string key = upperOf(myCall) + '|' + q.timeUtc + '|' + upperOf(q.call) + '|' + q.band + '|' + std::to_string(q.id);
  char buf[40];
  std::snprintf(buf, sizeof buf, "%016llx%016llx",
                static_cast<unsigned long long>(fnv1a(key, 14695981039346656037ull)),
                static_cast<unsigned long long>(fnv1a(key, 0x9e3779b97f4a7c15ull)));
  return buf;
}

std::string contactInfo(const Qso& q, const N1mmStation& st, int serial, const N1mmScore& score) {
  const std::string myCall = upperOf(st.myCall);
  const std::string freq = std::to_string(tensOfHz(q.freqHz));
  // What came back: a serial number, or a zone and a place, or a place alone.
  const std::vector<std::string> rcvd = words(upperOf(q.exchRcvd));
  std::string rcvNr = "0", zone = "0", exchange;
  const bool zoneFirst = upperOf(st.contest) == "CQ-WW-RTTY";
  for (size_t i = 0; i < rcvd.size(); ++i) {
    if (i == 0 && allDigits(rcvd[i]) && rcvd[i].size() <= 6) {
      const std::string n = std::to_string(std::stol(rcvd[i]));
      if (zoneFirst) zone = n;
      else rcvNr = n;
      continue;
    }
    if (!exchange.empty()) exchange += ' ';
    exchange += rcvd[i];
  }
  if (zone == "0" && score.zone > 0) zone = std::to_string(score.zone);
  // The serial number is sent only where the exchange has one.
  const bool sendsSerial = st.sentExchange.find_first_not_of(" \t") == std::string::npos ||
                           st.sentExchange.find('#') != std::string::npos;

  std::string x = kDeclaration;
  x += "<contactinfo>\n";
  element(x, "app", "GTTY");
  element(x, "contestname", n1mmContestName(st.contest));
  element(x, "contestnr", "1");
  element(x, "timestamp", q.timeUtc);
  element(x, "mycall", myCall);
  element(x, "band", band(q.freqHz, q.band));
  element(x, "rxfreq", freq);
  element(x, "txfreq", freq);
  element(x, "operator", upperOf(st.opCall.empty() ? st.myCall : st.opCall));
  element(x, "mode", upperOf(q.mode));
  element(x, "call", upperOf(q.call));
  element(x, "countryprefix", score.countryPrefix);
  element(x, "wpxprefix", wpxPrefix(q.call));
  element(x, "stationprefix", myCall);
  element(x, "continent", score.continent);
  element(x, "snt", q.rstSent);
  element(x, "sntnr", sendsSerial ? std::to_string(serial) : "0");
  element(x, "rcv", q.rstRcvd);
  element(x, "rcvnr", rcvNr);
  element(x, "gridsquare", q.grid);
  element(x, "exchange1", exchange);
  element(x, "section", exchange);
  element(x, "comment", q.comment);
  element(x, "qth", q.qth);
  element(x, "name", q.name);
  element(x, "power", "");
  element(x, "misctext", "");
  element(x, "zone", zone);
  element(x, "prec", "");
  element(x, "ck", "0");
  element(x, "ismultiplier1", score.mult[0] ? "1" : "0");
  element(x, "ismultiplier2", score.mult[1] ? "1" : "0");
  element(x, "ismultiplier3", score.mult[2] ? "1" : "0");
  element(x, "points", std::to_string(score.points));
  element(x, "radionr", "1");
  element(x, "run1run2", "1");
  element(x, "RoverLocation", "");
  element(x, "RadioInterfaced", "1");
  element(x, "NetworkedCompNr", "0");
  element(x, "IsOriginal", "True");
  element(x, "NetBiosName", stationName(st));
  element(x, "IsRunQSO", "0");
  element(x, "StationName", stationName(st));
  element(x, "ID", contactId(q, st.myCall));
  element(x, "IsClaimedQso", "1");
  element(x, "oldtimestamp", q.timeUtc);
  element(x, "oldcall", upperOf(q.call));
  element(x, "SentExchange", upperOf(q.exchSent));
  x += "</contactinfo>\n";
  return x;
}

std::string radioInfo(const N1mmRadio& r, const N1mmStation& st) {
  const std::string myCall = upperOf(st.myCall);
  const double txHz = r.txHz > 0 ? r.txHz : r.rxHz;
  std::string x = kDeclaration;
  x += "<RadioInfo>\n";
  element(x, "app", "GTTY");
  element(x, "StationName", stationName(st));
  element(x, "RadioNr", "1");
  element(x, "Freq", std::to_string(tensOfHz(r.rxHz)));
  element(x, "TXFreq", std::to_string(tensOfHz(txHz)));
  element(x, "Mode", upperOf(r.mode));
  element(x, "mycall", myCall);
  element(x, "OpCall", upperOf(st.opCall.empty() ? st.myCall : st.opCall));
  element(x, "IsRunning", r.running ? "True" : "False");
  element(x, "FocusEntry", "0");
  element(x, "EntryWindowHwnd", "0");
  element(x, "Antenna", "0");
  element(x, "Rotors", "");
  element(x, "FocusRadioNr", "1");
  element(x, "IsStereo", "False");
  element(x, "IsSplit", tensOfHz(txHz) != tensOfHz(r.rxHz) ? "True" : "False");
  element(x, "ActiveRadioNr", "1");
  element(x, "IsTransmitting", r.transmitting ? "True" : "False");
  element(x, "FunctionKeyCaption", "");
  element(x, "RadioName", "");
  element(x, "AuxAntSelected", "-1");
  element(x, "AuxAntSelectedName", "");
  element(x, "IsConnected", r.connected ? "True" : "False");
  x += "</RadioInfo>\n";
  return x;
}

std::string appInfo(const N1mmStation& st) {
  std::string x = kDeclaration;
  x += "<AppInfo>\n";
  element(x, "app", "GTTY");
  element(x, "dbname", st.database);
  element(x, "contestnr", "1");
  element(x, "contestname", n1mmContestName(st.contest));
  element(x, "StationName", stationName(st));
  element(x, "mycall", upperOf(st.myCall));
  x += "</AppInfo>\n";
  return x;
}

}  // namespace n1mm

N1mmUdpSender::~N1mmUdpSender() { close(); }

bool N1mmUdpSender::open(const std::string& host, uint16_t port, std::string& err) {
  close();
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_DGRAM;
  addrinfo* res = nullptr;
  net::init();
  int rc = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res);
  if (rc != 0 || !res) { err = std::string("resolve ") + host + ": " + gai_strerror(rc); return false; }
  fd_ = net::socketFd(res->ai_family, SOCK_DGRAM, 0, /*nonblock=*/true);
  if (fd_ < 0) { err = std::strerror(net::lastError()); freeaddrinfo(res); return false; }
  dest_.assign(reinterpret_cast<uint8_t*>(res->ai_addr), reinterpret_cast<uint8_t*>(res->ai_addr) + res->ai_addrlen);
  if (res->ai_family == AF_INET) {
    // A subnet's broadcast address is refused without this; it does no harm otherwise.
    int on = 1;
    setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
    auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
    if ((ntohl(sin->sin_addr.s_addr) >> 28) == 0xE) {   // multicast: stay on this network
      unsigned char ttl = 1;
      setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char*>(&ttl), sizeof ttl);
    }
  }
  freeaddrinfo(res);
  return true;
}

void N1mmUdpSender::close() {
  if (fd_ >= 0) { net::closeFd(fd_); fd_ = -1; }
  dest_.clear();
}

bool N1mmUdpSender::send(const std::string& document) {
  if (fd_ < 0) return false;
  ssize_t n = ::sendto(fd_, document.data(), document.size(), 0,
                       reinterpret_cast<const sockaddr*>(dest_.data()), static_cast<socklen_t>(dest_.size()));
  return n == static_cast<ssize_t>(document.size());
}

}  // namespace gtty
