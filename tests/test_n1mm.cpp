// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The N1MM Logger+ UDP broadcasts gtty sends: the contactinfo, RadioInfo and AppInfo
// documents, element by element as N1MM's manual lists them, and a datagram over loopback.
#include <cstring>
#include <string>
#include <vector>

#include "core/net/n1mm_udp.h"
#include "core/net/socket_compat.h"
#include "check.h"

using namespace gtty;

namespace {

// The text of the first <name> element; "\x01" when there is none.
std::string el(const std::string& xml, const std::string& name) {
  const std::string open = "<" + name + ">", close = "</" + name + ">";
  size_t a = xml.find(open);
  if (a == std::string::npos) return "\x01";
  a += open.size();
  size_t b = xml.find(close, a);
  if (b == std::string::npos) return "\x01";
  return xml.substr(a, b - a);
}

// Every element is closed, in order, inside one root: enough to say an XML reader takes it.
bool wellFormed(const std::string& xml, const std::string& root) {
  const std::string decl = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
  if (xml.compare(0, decl.size(), decl) != 0) return false;
  size_t i = decl.size();
  std::vector<std::string> open;
  bool sawRoot = false;
  while (i < xml.size()) {
    if (xml[i] != '<') { ++i; continue; }
    size_t e = xml.find('>', i);
    if (e == std::string::npos) return false;
    std::string tag = xml.substr(i + 1, e - i - 1);
    if (!tag.empty() && tag[0] == '/') {
      if (open.empty() || open.back() != tag.substr(1)) return false;
      open.pop_back();
    } else {
      if (open.empty()) { if (sawRoot || tag != root) return false; sawRoot = true; }
      open.push_back(tag);
    }
    i = e + 1;
  }
  return sawRoot && open.empty();
}

}  // namespace

int main() {
  // ----------------------------------------------- the small parts
  CHECK_EQ(n1mm::xmlEscape("A&B <c> \"d\" 'e'"), std::string("A&amp;B &lt;c&gt; &quot;d&quot; &apos;e&apos;"));
  CHECK_EQ(n1mm::xmlEscape("a\tb\nc"), std::string("a b c"));
  CHECK_EQ(n1mm::tensOfHz(3525190), 352519LL);          // N1MM's own example: 3.52519 MHz
  CHECK_EQ(n1mm::tensOfHz(14080004), 1408000LL);
  CHECK_EQ(n1mm::tensOfHz(0), 0LL);
  CHECK_EQ(n1mm::band(3525190, ""), std::string("3.5"));
  CHECK_EQ(n1mm::band(1840000, ""), std::string("1.8"));
  CHECK_EQ(n1mm::band(14080000, "40m"), std::string("14"));   // the frequency decides
  CHECK_EQ(n1mm::band(0, "15m"), std::string("21"));
  CHECK_EQ(n1mm::band(0, ""), std::string(""));
  CHECK_EQ(n1mm::band(12345000, ""), std::string(""));

  Qso q;
  q.id = 17;
  q.timeUtc = "2026-02-14 00:02:31";
  q.call = "ve1sk";
  q.band = "40m";
  q.mode = "RTTY";
  q.freqHz = 7044900;
  q.rstSent = "599";
  q.rstRcvd = "579";
  q.exchSent = "042";
  q.exchRcvd = "0107";
  q.name = "Bob";
  q.grid = "FN84";
  q.comment = "R&R <tnx>";
  q.contest = "CQ-WPX-RTTY";
  N1mmStation st;
  st.myCall = "np3u";
  st.stationName = "a-very-long-computer-name";
  st.contest = "CQ-WPX-RTTY";
  st.sentExchange = "#";
  st.database = "logbook.sqlite";

  {
    const std::string id = n1mm::contactId(q, "NP3U");
    CHECK_EQ(id.size(), static_cast<size_t>(32));
    CHECK(id.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK_EQ(id, n1mm::contactId(q, "np3u"));            // the same QSO, the same ID
    Qso other = q;
    other.id = 18;
    CHECK(id != n1mm::contactId(other, "NP3U"));
  }

  // ----------------------------------------------- contactinfo
  {
    const std::string x = n1mm::contactInfo(q, st, 42);
    CHECK(wellFormed(x, "contactinfo"));
    CHECK_EQ(el(x, "contestname"), std::string("CQWPXRTTY"));
    CHECK_EQ(el(x, "timestamp"), std::string("2026-02-14 00:02:31"));
    CHECK_EQ(el(x, "mycall"), std::string("NP3U"));
    CHECK_EQ(el(x, "band"), std::string("7"));
    CHECK_EQ(el(x, "rxfreq"), std::string("704490"));
    CHECK_EQ(el(x, "txfreq"), std::string("704490"));
    CHECK_EQ(el(x, "operator"), std::string("NP3U"));
    CHECK_EQ(el(x, "mode"), std::string("RTTY"));
    CHECK_EQ(el(x, "call"), std::string("VE1SK"));
    CHECK_EQ(el(x, "wpxprefix"), std::string("VE1"));
    CHECK_EQ(el(x, "snt"), std::string("599"));
    CHECK_EQ(el(x, "sntnr"), std::string("42"));
    CHECK_EQ(el(x, "rcv"), std::string("579"));
    CHECK_EQ(el(x, "rcvnr"), std::string("107"));
    CHECK_EQ(el(x, "zone"), std::string("0"));
    CHECK_EQ(el(x, "exchange1"), std::string(""));
    CHECK_EQ(el(x, "gridsquare"), std::string("FN84"));
    CHECK_EQ(el(x, "name"), std::string("Bob"));
    CHECK_EQ(el(x, "comment"), std::string("R&amp;R &lt;tnx&gt;"));
    CHECK_EQ(el(x, "points"), std::string("0"));
    CHECK_EQ(el(x, "IsOriginal"), std::string("True"));
    CHECK_EQ(el(x, "IsClaimedQso"), std::string("1"));
    CHECK_EQ(el(x, "StationName"), std::string("A-VERY-LONG-COM"));   // 15 characters
    CHECK_EQ(el(x, "ID"), n1mm::contactId(q, "NP3U"));
    CHECK_EQ(el(x, "oldcall"), std::string("VE1SK"));
    CHECK_EQ(el(x, "oldtimestamp"), std::string("2026-02-14 00:02:31"));
    CHECK_EQ(el(x, "SentExchange"), std::string("042"));
    // In the order N1MM sends them, which a reader that goes by position depends on.
    static const char* const order[] = {"app", "contestname", "contestnr", "timestamp", "mycall", "band", "rxfreq",
        "txfreq", "operator", "mode", "call", "countryprefix", "wpxprefix", "stationprefix", "continent", "snt",
        "sntnr", "rcv", "rcvnr", "gridsquare", "exchange1", "section", "comment", "qth", "name", "power", "misctext",
        "zone", "prec", "ck", "ismultiplier1", "ismultiplier2", "ismultiplier3", "points", "radionr", "run1run2",
        "RoverLocation", "RadioInterfaced", "NetworkedCompNr", "IsOriginal", "NetBiosName", "IsRunQSO",
        "StationName", "ID", "IsClaimedQso", "oldtimestamp", "oldcall", "SentExchange"};
    size_t at = 0;
    for (const char* name : order) {
      size_t found = x.find(std::string("<") + name + ">", at);
      CHECK(found != std::string::npos);
      if (found != std::string::npos) at = found;
    }

    CHECK_EQ(el(x, "countryprefix"), std::string(""));   // nothing known of the country or the score
    CHECK_EQ(el(x, "continent"), std::string(""));
    CHECK_EQ(el(x, "ismultiplier1"), std::string("0"));
    N1mmScore sc;                                         // and with them known
    sc.countryPrefix = "VE";
    sc.continent = "NA";
    sc.zone = 5;
    sc.points = 4;
    sc.mult[0] = sc.mult[2] = true;
    const std::string scored = n1mm::contactInfo(q, st, 42, sc);
    CHECK(wellFormed(scored, "contactinfo"));
    CHECK_EQ(el(scored, "countryprefix"), std::string("VE"));
    CHECK_EQ(el(scored, "continent"), std::string("NA"));
    CHECK_EQ(el(scored, "zone"), std::string("5"));       // the exchange had none
    CHECK_EQ(el(scored, "points"), std::string("4"));
    CHECK_EQ(el(scored, "ismultiplier1"), std::string("1"));
    CHECK_EQ(el(scored, "ismultiplier2"), std::string("0"));
    CHECK_EQ(el(scored, "ismultiplier3"), std::string("1"));

    // CQ WW RTTY: a zone and a place come back, and no serial number goes out.
    Qso w = q;
    w.contest = "CQ-WW-RTTY";
    w.exchSent = "05 CA";
    w.exchRcvd = "14 dx";
    N1mmStation ws = st;
    ws.contest = "CQ-WW-RTTY";
    ws.sentExchange = "05 CA";
    ws.opCall = "n0call";
    const std::string y = n1mm::contactInfo(w, ws, 42);
    CHECK_EQ(el(y, "contestname"), std::string("CQWWRTTY"));
    CHECK_EQ(el(y, "zone"), std::string("14"));
    N1mmScore other;
    other.zone = 15;
    CHECK_EQ(el(n1mm::contactInfo(w, ws, 42, other), "zone"), std::string("14"));   // the zone received stands
    CHECK_EQ(el(y, "rcvnr"), std::string("0"));
    CHECK_EQ(el(y, "exchange1"), std::string("DX"));
    CHECK_EQ(el(y, "sntnr"), std::string("0"));
    CHECK_EQ(el(y, "operator"), std::string("N0CALL"));
    CHECK_EQ(el(y, "SentExchange"), std::string("05 CA"));

    // Outside a contest, with nothing known but the call.
    Qso bare;
    bare.call = "K1ABC";
    bare.timeUtc = "2026-02-14 00:03:00";
    const std::string z = n1mm::contactInfo(bare, N1mmStation{}, 1);
    CHECK(wellFormed(z, "contactinfo"));
    CHECK_EQ(el(z, "contestname"), std::string("DX"));
    CHECK_EQ(el(z, "band"), std::string(""));
    CHECK_EQ(el(z, "rxfreq"), std::string("0"));
    CHECK_EQ(el(z, "sntnr"), std::string("1"));          // a blank exchange is the serial number
  }

  // ----------------------------------------------- RadioInfo and AppInfo
  {
    N1mmRadio r;
    r.rxHz = 14080000;
    r.mode = "psk31";
    r.connected = true;
    std::string x = n1mm::radioInfo(r, st);
    CHECK(wellFormed(x, "RadioInfo"));
    CHECK_EQ(el(x, "RadioNr"), std::string("1"));
    CHECK_EQ(el(x, "Freq"), std::string("1408000"));
    CHECK_EQ(el(x, "TXFreq"), std::string("1408000"));
    CHECK_EQ(el(x, "Mode"), std::string("PSK31"));
    CHECK_EQ(el(x, "mycall"), std::string("NP3U"));
    CHECK_EQ(el(x, "OpCall"), std::string("NP3U"));
    CHECK_EQ(el(x, "IsRunning"), std::string("False"));
    CHECK_EQ(el(x, "IsSplit"), std::string("False"));
    CHECK_EQ(el(x, "IsTransmitting"), std::string("False"));
    CHECK_EQ(el(x, "IsConnected"), std::string("True"));
    CHECK_EQ(el(x, "AuxAntSelected"), std::string("-1"));
    r.txHz = 14085000;
    r.transmitting = true;
    r.running = true;
    r.connected = false;
    x = n1mm::radioInfo(r, st);
    CHECK_EQ(el(x, "TXFreq"), std::string("1408500"));
    CHECK_EQ(el(x, "IsSplit"), std::string("True"));
    CHECK_EQ(el(x, "IsTransmitting"), std::string("True"));
    CHECK_EQ(el(x, "IsRunning"), std::string("True"));
    CHECK_EQ(el(x, "IsConnected"), std::string("False"));

    const std::string a = n1mm::appInfo(st);
    CHECK(wellFormed(a, "AppInfo"));
    CHECK_EQ(el(a, "dbname"), std::string("logbook.sqlite"));
    CHECK_EQ(el(a, "contestname"), std::string("CQWPXRTTY"));
    CHECK_EQ(el(a, "mycall"), std::string("NP3U"));
  }

  // ----------------------------------------------- over the wire
  {
    N1mmUdpSender closed;
    CHECK(!closed.isOpen());
    CHECK(!closed.send("x"));

    const int rx = net::socketFd(AF_INET, SOCK_DGRAM, 0);
    CHECK(rx >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(::bind(rx, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
    socklen_t len = sizeof addr;
    CHECK(::getsockname(rx, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
    const uint16_t port = ntohs(addr.sin_port);

    N1mmUdpSender tx;
    std::string err;
    CHECK(tx.open("127.0.0.1", port, err));
    CHECK(tx.isOpen());
    const std::string doc = n1mm::contactInfo(q, st, 42);
    CHECK(tx.send(doc));
    pollfd p = net::pollEntry(rx, POLLIN);
    CHECK(net::pollFds(&p, 1, 2000) == 1);
    char buf[8192];
    const ssize_t n = ::recv(rx, buf, sizeof buf, 0);
    CHECK(n == static_cast<ssize_t>(doc.size()));
    if (n > 0) CHECK_EQ(std::string(buf, static_cast<size_t>(n)), doc);   // one document, one datagram
    tx.close();
    CHECK(!tx.isOpen());
    CHECK(!tx.send(doc));
    CHECK(!tx.open("no such host.invalid", port, err));
    CHECK(!err.empty());
    net::closeFd(rx);
  }
  TEST_MAIN_END();
}
