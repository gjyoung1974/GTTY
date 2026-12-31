// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The logbook (SQLite), its ADIF export, the ADIF record handed to other programs, and
// finding a grid locator in received text.
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/log/adif.h"
#include "core/log/grid.h"
#include "core/log/logbook.h"
#include "check.h"

using namespace gtty;

namespace {
bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }
}

int main() {
  // ----------------------------------------------- grid locators
  CHECK(looksLikeGrid("FN31"));
  CHECK(looksLikeGrid("fn31pr"));
  CHECK(looksLikeGrid("AA00"));
  CHECK(looksLikeGrid("RR99xx"));
  CHECK(!looksLikeGrid("RR73"));        // the sign-off, not a square in the Arctic
  CHECK(!looksLikeGrid("rr73"));
  CHECK(!looksLikeGrid("SN31"));        // fields run A..R
  CHECK(!looksLikeGrid("FN31yz"));      // subsquares A..X
  CHECK(!looksLikeGrid("FN3"));
  CHECK(!looksLikeGrid("FN311"));
  CHECK(!looksLikeGrid("FNAB"));
  CHECK(!looksLikeGrid(""));
  CHECK_EQ(findGrid("W1AW DE N0CALL QTH NEWINGTON LOC FN31PR K"), std::string("FN31pr"));
  CHECK_EQ(findGrid("ur 599 in jo22 jo22 bk"), std::string("JO22"));
  CHECK_EQ(findGrid("TU RR73 EM48"), std::string("EM48"));
  CHECK_EQ(findGrid("CQ CQ DE W1AW"), std::string(""));
  CHECK_EQ(findGrid(""), std::string(""));
  CHECK_EQ(findGrid("grid:IO91wm."), std::string("IO91wm"));

  // ----------------------------------------------- ADIF mode and submode
  {
    std::string m, sub;
    adifMode("RTTY", m, sub);
    CHECK_EQ(m, std::string("RTTY")); CHECK(sub.empty());
    adifMode("PSK31", m, sub);
    CHECK_EQ(m, std::string("PSK")); CHECK_EQ(sub, std::string("PSK31"));
    adifMode("QPSK63", m, sub);
    CHECK_EQ(m, std::string("PSK")); CHECK_EQ(sub, std::string("QPSK63"));
    adifMode("OLIVIA 8/250", m, sub);
    CHECK_EQ(m, std::string("OLIVIA")); CHECK_EQ(sub, std::string("OLIVIA 8/250"));
    adifMode("CONTESTIA 4/250", m, sub);
    CHECK_EQ(m, std::string("CONTESTI")); CHECK(sub.empty());
    adifMode("CW", m, sub);
    CHECK_EQ(m, std::string("CW")); CHECK(sub.empty());
    adifMode("FT8", m, sub);              // nothing gtty has: stands as it is
    CHECK_EQ(m, std::string("FT8")); CHECK(sub.empty());
  }

  // ----------------------------------------------- one record
  Qso q;
  q.timeUtc = "2026-03-14 15:09:26";
  q.call = "W1AW";
  q.band = "20m";
  q.mode = "PSK31";
  q.freqHz = 14070150;
  q.rstSent = "599";
  q.rstRcvd = "579";
  q.exchSent = "001";
  q.name = "Hiram";
  q.grid = "FN31pr";
  {
    std::string w = adifRecord(q, "N0CALL", "EM48", AdifStyle::Wsjtx);
    CHECK(has(w, "<call:4>W1AW"));
    CHECK(has(w, "<gridsquare:6>FN31pr"));
    CHECK(has(w, "<mode:3>PSK"));
    CHECK(has(w, "<submode:5>PSK31"));
    CHECK(has(w, "<rst_sent:3>599"));
    CHECK(has(w, "<rst_rcvd:3>579"));
    CHECK(has(w, "<qso_date:8>20260314"));
    CHECK(has(w, "<time_on:6>150926"));
    CHECK(has(w, "<qso_date_off:8>20260314"));
    CHECK(has(w, "<band:3>20m"));
    CHECK(has(w, "<freq:9>14.070150"));
    CHECK(has(w, "<station_callsign:6>N0CALL"));
    CHECK(has(w, "<my_gridsquare:4>EM48"));
    CHECK(has(w, "<stx_string:3>001"));
    CHECK(has(w, "<name:5>Hiram"));
    CHECK(!has(w, "srx_string"));        // empty fields are left out
    CHECK(!has(w, "qth"));
    CHECK(!has(w, "comment"));
    CHECK(w.size() > 5 && w.compare(w.size() - 5, 5, "<EOR>") == 0);

    std::string f = adifRecord(q, "", "", AdifStyle::Fldigi);
    CHECK(has(f, "<CALL:4>W1AW"));
    CHECK(has(f, "<SUBMODE:5>PSK31"));
    CHECK(!has(f, "STATION_CALLSIGN"));
    CHECK(f.compare(f.size() - 5, 5, "<eor>") == 0);

    Qso bare;                            // no time, no frequency: no fields made of nothing
    bare.call = "K1ABC";
    bare.timeUtc.clear();
    std::string b = adifRecord(bare, "", "", AdifStyle::Wsjtx);
    CHECK(has(b, "<call:5>K1ABC"));
    CHECK(has(b, "<mode:4>RTTY"));
    CHECK(!has(b, "qso_date"));
    CHECK(!has(b, "time_on"));
    CHECK(!has(b, "freq"));
    CHECK(!has(b, "submode"));
  }

  // ----------------------------------------------- the logbook
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("gtty-test-log-" + std::to_string(getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string db = (dir / "log.sqlite").string();
  {
    Logbook lb;
    std::string err;
    CHECK(!lb.isOpen());
    CHECK_EQ(lb.count(), 0);                       // closed: nothing, and no crash
    CHECK(lb.recent(10).empty());
    CHECK(!lb.isDupe("W1AW", "20m", "RTTY"));
    Qso closed = q;
    CHECK(!lb.add(closed, err));
    CHECK(!lb.open((dir / "no-such-dir" / "log.sqlite").string(), err));
    CHECK(!err.empty());
    CHECK(!lb.isOpen());

    err.clear();
    CHECK(lb.open(db, err));
    CHECK(lb.isOpen());
    CHECK_EQ(lb.count(), 0);
    Qso a = q;
    CHECK(lb.add(a, err));
    CHECK(a.id > 0);
    Qso b;
    b.timeUtc = "2026-03-14 16:00:00";
    b.call = "K1ABC";
    b.band = "40m";
    b.mode = "RTTY";
    b.freqHz = 7040000;
    b.exchRcvd = "CT";
    b.comment = "it's <a> \"test\"";            // quotes and brackets go in and come out
    CHECK(lb.add(b, err));
    CHECK(b.id > a.id);
    CHECK_EQ(lb.count(), 2);

    // Dupes are per call, band and mode.
    CHECK(lb.isDupe("W1AW", "20m", "PSK31"));
    CHECK(!lb.isDupe("W1AW", "40m", "PSK31"));
    CHECK(!lb.isDupe("W1AW", "20m", "RTTY"));
    CHECK(!lb.isDupe("W1AX", "20m", "PSK31"));
    CHECK(lb.isDupe("w1aw", "20M", "psk31"));          // however the caller wrote them
    CHECK(!lb.isDupe("w1aw", "40m", "psk31"));

    auto recent = lb.recent(10);
    CHECK_EQ(recent.size(), size_t{2});
    if (recent.size() == 2) {
      CHECK_EQ(recent[0].call, std::string("K1ABC"));   // newest first
      CHECK_EQ(recent[0].comment, b.comment);
      CHECK_EQ(recent[0].exchRcvd, std::string("CT"));
      CHECK_EQ(recent[1].call, std::string("W1AW"));
      CHECK_EQ(recent[1].grid, std::string("FN31pr"));
      CHECK_EQ(recent[1].freqHz, 14070150.0);
      CHECK_EQ(recent[1].timeUtc, q.timeUtc);
    }
    CHECK_EQ(lb.recent(1).size(), size_t{1});
    auto found = lb.find("W1AW");
    CHECK_EQ(found.size(), size_t{1});
    if (!found.empty()) CHECK_EQ(found[0].name, std::string("Hiram"));
    CHECK(lb.find("ZZ9ZZ").empty());
    CHECK_EQ(lb.find("w1aw").size(), size_t{1});

    const std::string adi = (dir / "out.adi").string();
    CHECK(lb.exportAdif(adi, err));
    std::stringstream ss;
    ss << std::ifstream(adi).rdbuf();
    const std::string text = ss.str();
    CHECK(has(text, "<EOH>"));
    CHECK(has(text, "<CALL:4>W1AW"));
    CHECK(has(text, "<MODE:3>PSK"));
    CHECK(has(text, "<SUBMODE:5>PSK31"));
    CHECK(has(text, "<FREQ:9>14.070150"));
    CHECK(has(text, "<QSO_DATE:8>20260314"));
    CHECK(has(text, "<TIME_ON:6>150926"));
    CHECK(has(text, "<CALL:5>K1ABC"));
    CHECK(has(text, "<COMMENT:15>it's <a> \"test\""));
    size_t records = 0;
    for (size_t at = 0; (at = text.find("<EOR>", at)) != std::string::npos; ++at) ++records;
    CHECK_EQ(records, size_t{2});
    CHECK(!lb.exportAdif((dir / "no-such-dir" / "out.adi").string(), err));
    lb.close();
    CHECK(!lb.isOpen());
  }
  {
    Logbook again;                                  // what was logged is there next time
    std::string err;
    CHECK(again.open(db, err));
    CHECK_EQ(again.count(), 2);
    CHECK(again.isDupe("K1ABC", "40m", "RTTY"));

    // search, update, remove
    auto all = again.search("", 100);
    CHECK_EQ(all.size(), size_t{2});
    auto found = again.search("w1aw", 100);
    CHECK_EQ(found.size(), size_t{1});
    Qso edited = found[0];
    edited.name = "Hiram Percy";
    edited.rstRcvd = "599";
    CHECK(again.update(edited, err));
    auto afterEdit = again.find("W1AW");
    CHECK_EQ(afterEdit.size(), size_t{1});
    CHECK_EQ(afterEdit[0].name, std::string("Hiram Percy"));
    CHECK_EQ(afterEdit[0].rstRcvd, std::string("599"));
    // A QSO that is not there: said, and nothing else is touched.
    Qso gone = edited;
    gone.id = 9999;
    err.clear();
    CHECK(!again.update(gone, err));
    CHECK(!err.empty());
    err.clear();
    CHECK(!again.remove(9999, err));
    CHECK(!err.empty());
    CHECK_EQ(again.count(), 2);
    // Removed with the note of its upload, and the other QSO's stays.
    const int64_t other = again.find("K1ABC")[0].id;
    CHECK(again.markUploaded(edited.id, "lotw"));
    CHECK(again.markUploaded(other, "lotw"));
    CHECK_EQ(again.countNotUploaded("lotw"), 0);
    CHECK(again.remove(edited.id, err));
    CHECK_EQ(again.count(), 1);
    CHECK(again.find("W1AW").empty());
    CHECK_EQ(again.countNotUploaded("lotw"), 0);
    CHECK_EQ(again.notUploaded("qrz", 10).size(), size_t{1});
  }
  // A file that is not a logbook is refused, and not kept open.
  {
    const std::string junk = (dir / "notes.txt").string();
    std::ofstream(junk) << "this is not an SQLite database, however long the text in it may be\n";
    Logbook lb;
    std::string err;
    CHECK(!lb.open(junk, err));
    CHECK(!err.empty());
    CHECK(!lb.isOpen());
  }
  // The form a QSO's time must have.
  {
    CHECK(Logbook::isTimeUtc("2026-03-14 15:09:26"));
    CHECK(Logbook::isTimeUtc(Logbook::nowUtc()));
    CHECK(!Logbook::isTimeUtc(""));
    CHECK(!Logbook::isTimeUtc("2026-03-14"));
    CHECK(!Logbook::isTimeUtc("2026-03-14 15:09"));
    CHECK(!Logbook::isTimeUtc("2026-13-14 15:09:26"));
    CHECK(!Logbook::isTimeUtc("2026-03-14 24:09:26"));
    CHECK(!Logbook::isTimeUtc("2026/03/14 15:09:26"));
    CHECK(!Logbook::isTimeUtc("2026-03-14T15:09:26"));
    CHECK(!Logbook::isTimeUtc("14-03-2026 15:09:26 "));
  }
  // nowUtc: "YYYY-MM-DD HH:MM:SS"
  {
    std::string now = Logbook::nowUtc();
    CHECK_EQ(now.size(), size_t{19});
    CHECK(now.size() == 19 && now[4] == '-' && now[7] == '-' && now[10] == ' ' && now[13] == ':' && now[16] == ':');
  }
  fs::remove_all(dir);
  TEST_MAIN_END();
}
