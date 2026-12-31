// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Contests and the Cabrillo log: the sent exchange, the WPX prefix, the QSO line as the
// CQ WW RTTY and CQ WPX RTTY robots show it, the header, and the logbook's part in it
// (which QSOs belong to a contest, and what a dupe is while one is on).
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include <sqlite3.h>

#include "core/log/cabrillo.h"
#include "core/log/contest.h"
#include "core/log/logbook.h"
#include "check.h"

using namespace gtty;

namespace {
bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }
}

int main() {
  // ----------------------------------------------- the contests known by name
  CHECK(findContest("CQ-WW-RTTY") != nullptr);
  CHECK(findContest("cq-wpx-rtty") != nullptr);
  CHECK(findContest("ARRL-RTTY") != nullptr);
  CHECK(findContest("NO-SUCH-TEST") == nullptr);
  CHECK(findContest("") == nullptr);
  CHECK_EQ(n1mmContestName(""), std::string("DX"));
  CHECK_EQ(n1mmContestName("CQ-WPX-RTTY"), std::string("CQWPXRTTY"));
  CHECK_EQ(n1mmContestName("bartg-rtty"), std::string("BARTG-RTTY"));   // not in the list: as it is

  // ----------------------------------------------- the sent exchange
  CHECK_EQ(expandExchange("#", 1), std::string("001"));
  CHECK_EQ(expandExchange("#", 1234), std::string("1234"));
  CHECK_EQ(expandExchange("", 7), std::string("007"));          // blank: the serial number, as before
  CHECK_EQ(expandExchange("   ", 7), std::string("007"));
  CHECK_EQ(expandExchange("05 ca", 7), std::string("05 CA"));
  CHECK_EQ(expandExchange(" 14 DX ", 7), std::string("14 DX"));
  CHECK_EQ(expandExchange("# MA", 42), std::string("042 MA"));

  // ----------------------------------------------- WPX prefixes
  CHECK_EQ(wpxPrefix("N8BJQ"), std::string("N8"));
  CHECK_EQ(wpxPrefix("w1aw"), std::string("W1"));
  CHECK_EQ(wpxPrefix("HG25ABC"), std::string("HG25"));
  CHECK_EQ(wpxPrefix("9A3A"), std::string("9A3"));
  CHECK_EQ(wpxPrefix("S55A"), std::string("S55"));
  CHECK_EQ(wpxPrefix("RAEM"), std::string("RA0"));            // no digit: two letters and a zero
  CHECK_EQ(wpxPrefix("LX/DL1ABC"), std::string("LX0"));
  CHECK_EQ(wpxPrefix("KH6/W1AW"), std::string("KH6"));
  CHECK_EQ(wpxPrefix("N8BJQ/KH9"), std::string("KH9"));
  CHECK_EQ(wpxPrefix("WN5N/7"), std::string("WN7"));
  CHECK_EQ(wpxPrefix("DL1ABC/P"), std::string("DL1"));
  CHECK_EQ(wpxPrefix("DL1ABC/MM"), std::string("DL1"));
  CHECK_EQ(wpxPrefix("W1AW/QRP"), std::string("W1"));
  CHECK_EQ(wpxPrefix(""), std::string(""));
  CHECK_EQ(wpxPrefix("/"), std::string(""));

  // ----------------------------------------------- the QSO line
  Qso q;
  q.timeUtc = "2008-09-27 00:06:41";
  q.call = "va3pc";
  q.band = "20m";
  q.mode = "RTTY";
  q.freqHz = 14073450;
  q.rstSent = "599";
  q.rstRcvd = "599";
  q.exchSent = "10 DX";
  q.exchRcvd = "04 ON";
  q.contest = "CQ-WW-RTTY";
  // The line the CQ WW RTTY robot's page shows, less its transmitter column.
  CHECK_EQ(cabrilloQsoLine(q, "hc8n"), std::string("QSO: 14073 RY 2008-09-27 0006 HC8N          599 10 DX  VA3PC         599 04 ON"));
  CHECK_EQ(cabrilloQsoLine(q, "HC8N", 0), std::string("QSO: 14073 RY 2008-09-27 0006 HC8N          599 10 DX  VA3PC         599 04 ON  0"));
  {
    Qso w = q;                                   // CQ WPX RTTY: serial numbers
    w.timeUtc = "2009-02-14 00:02:00";
    w.call = "VE1SK";
    w.band = "40m";
    w.freqHz = 7044900;
    w.exchSent = "001";
    w.exchRcvd = "001";
    CHECK_EQ(cabrilloQsoLine(w, "NP3U"), std::string("QSO:  7044 RY 2009-02-14 0002 NP3U          599 001    VE1SK         599 001"));
    w.freqHz = 0;                                // no rig: the bottom of the band
    CHECK(has(cabrilloQsoLine(w, "NP3U"), "QSO:  7000 RY "));
    w.mode = "PSK31";
    CHECK(has(cabrilloQsoLine(w, "NP3U"), " DG 2009-02-14 "));
    w.band = "6m";
    w.freqHz = 50313000;                         // VHF: the band, not the frequency
    CHECK(has(cabrilloQsoLine(w, "NP3U"), "QSO:    50 DG "));
    Qso bare;                                    // nothing known: still one whole line
    bare.call = "K1ABC";
    bare.timeUtc.clear();
    CHECK(has(cabrilloQsoLine(bare, "N0CALL"), "QSO:     0 RY 0000-00-00 0000 N0CALL "));
  }
  CHECK_EQ(std::string(cabrilloMode("rtty")), std::string("RY"));
  CHECK_EQ(std::string(cabrilloMode("OLIVIA 8/250")), std::string("DG"));
  CHECK_EQ(std::string(cabrilloMode("CW")), std::string("CW"));

  // ----------------------------------------------- the whole log
  CabrilloHeader h;
  h.contest = "cq-ww-rtty";
  h.callsign = "hc8n";
  h.location = "dx";
  h.categoryPower = "HIGH";
  h.club = "Example Contest Club";
  h.createdBy = "gtty 1.0";
  h.name = "A. Operator\nSecond line";
  h.address = {"1 Main St", "", "Quito", "Ecuador"};
  h.operators = "hc8n n0call";
  h.soapbox = {"Fun."};
  {
    const std::string log = cabrilloLog(h, {q});
    CHECK(log.compare(0, 19, "START-OF-LOG: 3.0\r\n") == 0);
    CHECK(has(log, "\r\nCONTEST: CQ-WW-RTTY\r\n"));
    CHECK(has(log, "\r\nCALLSIGN: HC8N\r\n"));
    CHECK(has(log, "\r\nLOCATION: DX\r\n"));
    CHECK(has(log, "\r\nCATEGORY-OPERATOR: SINGLE-OP\r\n"));
    CHECK(has(log, "\r\nCATEGORY-ASSISTED: NON-ASSISTED\r\n"));
    CHECK(has(log, "\r\nCATEGORY-BAND: ALL\r\n"));
    CHECK(has(log, "\r\nCATEGORY-MODE: RTTY\r\n"));
    CHECK(has(log, "\r\nCATEGORY-POWER: HIGH\r\n"));
    CHECK(has(log, "\r\nCATEGORY-TRANSMITTER: ONE\r\n"));
    CHECK(!has(log, "CATEGORY-OVERLAY"));            // blank: left out
    CHECK(!has(log, "CATEGORY-STATION"));
    CHECK(!has(log, "CLAIMED-SCORE"));
    CHECK(!has(log, "EMAIL"));
    CHECK(has(log, "\r\nCLUB: Example Contest Club\r\n"));
    CHECK(has(log, "\r\nCREATED-BY: gtty 1.0\r\n"));
    CHECK(has(log, "\r\nNAME: A. Operator Second line\r\n"));   // a value is one line
    CHECK(has(log, "\r\nADDRESS: 1 Main St\r\nADDRESS: Quito\r\nADDRESS: Ecuador\r\n"));
    CHECK(has(log, "\r\nOPERATORS: HC8N N0CALL\r\n"));
    CHECK(has(log, "\r\nSOAPBOX: Fun.\r\n"));
    CHECK(has(log, "\r\nQSO: 14073 RY 2008-09-27 0006 HC8N          599 10 DX  VA3PC         599 04 ON\r\n"));
    const std::string end = "END-OF-LOG:\r\n";
    CHECK(log.size() > end.size() && log.compare(log.size() - end.size(), end.size(), end) == 0);
    for (size_t i = 0; i < log.size(); ++i)          // no bare line feed anywhere
      if (log[i] == '\n') CHECK(i > 0 && log[i - 1] == '\r');

    CabrilloHeader m = h;                            // multi-operator: the transmitter column
    m.categoryOperator = "multi-op";
    Qso p = q;
    p.mode = "PSK31";
    const std::string multi = cabrilloLog(m, {q, p});
    CHECK(has(multi, "CATEGORY-OPERATOR: MULTI-OP\r\n"));
    CHECK(has(multi, "599 04 ON  0\r\n"));
    CHECK(has(multi, "CATEGORY-MODE: DIGI\r\n"));    // not RTTY alone
    Qso c = q;                                       // received in CW (issue #157)
    c.mode = "CW";
    CHECK(has(cabrilloLog(h, {c}), "CATEGORY-MODE: CW\r\n"));
    CHECK(has(cabrilloLog(h, {q, c}), "CATEGORY-MODE: MIXED\r\n"));

    const std::string empty = cabrilloLog(CabrilloHeader{}, {});
    CHECK(has(empty, "CONTEST:\r\n"));               // the tags a robot looks for are always there
    CHECK(has(empty, "CALLSIGN:\r\n"));
    CHECK(!has(empty, "QSO:"));
  }

  // ----------------------------------------------- the logbook and contests
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("gtty-test-cabrillo-" + std::to_string(getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  std::string err;
  {
    // A logbook from before there was a contest column is brought up to date, QSOs kept.
    const std::string old = (dir / "old.sqlite").string();
    sqlite3* raw = nullptr;
    CHECK(sqlite3_open(old.c_str(), &raw) == SQLITE_OK);
    CHECK(sqlite3_exec(raw,
        "CREATE TABLE qsos (id INTEGER PRIMARY KEY AUTOINCREMENT, time_utc TEXT NOT NULL, call TEXT NOT NULL,"
        " band TEXT, mode TEXT, freq_hz REAL, rst_sent TEXT, rst_rcvd TEXT, exch_sent TEXT,"
        " exch_rcvd TEXT, name TEXT, qth TEXT, grid TEXT, comment TEXT);"
        "INSERT INTO qsos(time_utc,call,band,mode) VALUES('2025-01-01 00:00:00','W1AW','20m','RTTY');",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(raw);
    Logbook lb;
    CHECK(lb.open(old, err));
    CHECK_EQ(lb.count(), 1);
    CHECK_EQ(lb.recent(1)[0].call, std::string("W1AW"));
    CHECK(lb.recent(1)[0].contest.empty());
    Qso n = q;
    CHECK(lb.add(n, err));
    CHECK_EQ(lb.recent(1)[0].contest, std::string("CQ-WW-RTTY"));
    lb.close();
    CHECK(lb.open(old, err));                        // and opens again as it now is
    CHECK_EQ(lb.count(), 2);
  }
  {
    Logbook lb;
    CHECK(lb.forContest("CQ-WPX-RTTY", "").empty());  // closed: nothing, and no crash
    CHECK_EQ(lb.countContest("CQ-WPX-RTTY", ""), 0);
    CHECK(lb.open((dir / "log.sqlite").string(), err));
    auto add = [&](const char* time, const char* call, const char* band, const char* mode, const char* contest) {
      Qso a;
      a.timeUtc = time; a.call = call; a.band = band; a.mode = mode; a.contest = contest;
      a.exchSent = "001"; a.exchRcvd = "002";
      CHECK(lb.add(a, err));
    };
    add("2025-02-08 01:00:00", "W1AW", "20m", "RTTY", "CQ-WPX-RTTY");    // last year's running
    add("2026-02-14 00:05:00", "K1ABC", "40m", "RTTY", "CQ-WPX-RTTY");
    add("2026-02-14 00:01:00", "W1AW", "20m", "RTTY", "CQ-WPX-RTTY");    // logged later, made earlier
    add("2026-02-14 00:09:00", "N0CALL", "20m", "PSK31", "");            // a QSO outside the contest
    add("2026-02-14 00:10:00", "DL1ABC", "20m", "RTTY", "CQ-WW-RTTY");

    const auto all = lb.forContest("cq-wpx-rtty", "");
    CHECK_EQ(all.size(), static_cast<size_t>(3));
    const auto now = lb.forContest("CQ-WPX-RTTY", "2026-02-14");
    CHECK_EQ(now.size(), static_cast<size_t>(2));
    CHECK_EQ(now[0].call, std::string("W1AW"));                          // in order of time
    CHECK_EQ(now[1].call, std::string("K1ABC"));
    CHECK_EQ(lb.countContest("CQ-WPX-RTTY", "2026-02-14"), 2);
    CHECK_EQ(lb.countContest("NO-SUCH-TEST", ""), 0);

    // No contest: a dupe is a call worked on the band in the mode, whenever.
    CHECK(lb.isDupe("w1aw", "20m", "RTTY"));
    CHECK(!lb.isDupe("W1AW", "20m", "PSK31"));
    CHECK(lb.isDupe("N0CALL", "20m", "PSK31"));
    // In the contest: only its QSOs, from its start, and once a band whatever the mode.
    lb.setContest("CQ-WPX-RTTY", "2026-02-14");
    CHECK_EQ(lb.contest(), std::string("CQ-WPX-RTTY"));
    CHECK(lb.isDupe("W1AW", "20m", "RTTY"));
    CHECK(lb.isDupe("W1AW", "20m", "PSK31"));
    CHECK(!lb.isDupe("W1AW", "40m", "RTTY"));
    CHECK(!lb.isDupe("N0CALL", "20m", "PSK31"));                         // worked, but not in the contest
    CHECK(!lb.isDupe("DL1ABC", "20m", "RTTY"));                          // another contest
    lb.setContest("CQ-WPX-RTTY", "2026-02-15");
    CHECK(!lb.isDupe("W1AW", "20m", "RTTY"));                            // before the start
    lb.setContest("", "");
    CHECK(lb.isDupe("DL1ABC", "20m", "RTTY"));

    // To a file, and the ADIF export names the contest.
    CabrilloHeader wh;
    wh.contest = "CQ-WPX-RTTY";
    wh.callsign = "N0CALL";
    const std::string path = (dir / "log.cbr").string();
    CHECK(writeCabrillo(path, wh, now, err));
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    CHECK_EQ(ss.str(), cabrilloLog(wh, now));
    CHECK(!writeCabrillo((dir / "no-such-dir" / "log.cbr").string(), wh, now, err));
    CHECK(!err.empty());
    const std::string adi = (dir / "log.adi").string();
    CHECK(lb.exportAdif(adi, err));
    std::ifstream af(adi);
    std::stringstream as;
    as << af.rdbuf();
    CHECK(has(as.str(), "<CONTEST_ID:11>CQ-WPX-RTTY"));
  }
  fs::remove_all(dir);
  TEST_MAIN_END();
}
