// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The country file (cty.dat) and the claimed score of CQ WW RTTY, CQ WPX RTTY and the
// ARRL RTTY Roundup. The country file here is a cut of the real one, in its format.
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/log/cty.h"
#include "core/log/scoring.h"
#include "check.h"

using namespace gtty;

namespace {

const char* const kCty =
    "Fed. Rep. of Germany:     14:  28:  EU:   51.00:   -10.00:    -1.0:  DL:\r\n"
    "    DA,DB,DC,DD,DF,DG,DH,DJ,DK,DL,DM,DN,DO,DP,DQ,DR;\r\n"
    "United States:            05:  08:  NA:   37.53:    91.67:     5.0:  K:\r\n"
    "    AA,AB,AC,AD,AE,AF,AG,AI,AJ,AK,K,N,W,\r\n"
    "    K6(3)[6],N6(3)[6],W6(3)[6],K7(3)[6],=W1AW(5)[8],=K6ZZZ(5)[8],=KH6XX/W4;\r\n"
    "Canada:                   05:  09:  NA:   44.35:    78.75:     5.0:  VE:\r\n"
    "    VA,VE,VO,VY,VE7(3)[2],VO2(2)[9],VY1(1)[2];\r\n"
    "Hawaii:                   31:  61:  OC:   21.12:   157.48:    10.0:  KH6:\r\n"
    "    AH6,AH7,KH6,KH7,NH6,NH7,WH6,WH7,=K1HI;\r\n"
    "Alaska:                   01:  01:  NA:   61.40:   148.87:     8.0:  KL:\r\n"
    "    AL,KL,NL,WL;\r\n"
    "Italy:                    15:  28:  EU:   42.82:   -12.58:    -1.0:  I:\r\n"
    "    I;\r\n"
    "Sicily:                   15:  28:  EU:   37.50:   -14.00:    -1.0:  *IT9:\r\n"
    "    IB9,ID9,IE9,IF9,II9,IJ9,IO9,IQ9,IR9,IT9,IU9,IW9,IY9,=IQ1QQ/9;\r\n"
    "Japan:                    25:  45:  AS:   36.40:  -138.38:    -9.0:  JA:\r\n"
    "    JA,JE,JF,JG,JH,JI,JJ,JK,JL,JM,JN,JO,JP,JQ,JR,JS,7J,7K,7L,7M,7N,8J;\r\n"
    "Asiatic Turkey:           20:  39:  AS:   39.18:   -35.65:    -2.0:  TA:\r\n"
    "    TA,TB,TC,YM;\r\n"
    "European Turkey:          20:  39:  EU:   41.02:   -28.97:    -2.0:  *TA1:\r\n"
    "    TA1,TB1,TC1,YM1;\r\n"
    "European Russia:          16:  29:  EU:   53.65:   -41.37:    -4.0:  UA:\r\n"
    "    R,U,=R9XX(17)[30]{AS};\r\n"
    "Ecuador:                  10:  12:  SA:   -1.40:    78.40:     5.0:  HC:\r\n"
    "    HC,HD;\r\n"
    "Galapagos Islands:        10:  12:  SA:   -0.78:    91.03:     6.0:  HC8:\r\n"
    "    HC8,HD8;\r\n"
    "Puerto Rico:              08:  11:  NA:   18.18:    66.55:     4.0:  KP4:\r\n"
    "    KP3,KP4,NP3,NP4,WP3,WP4;\r\n";

Qso qso(const char* call, const char* band, const char* rcvd) {
  Qso q;
  q.timeUtc = "2026-09-26 00:00:00";
  q.call = call;
  q.band = band;
  q.exchRcvd = rcvd;
  return q;
}

}  // namespace

int main() {
  // ----------------------------------------------- the country file
  CountryFile cty;
  CHECK(!cty.loaded());
  CHECK(!cty.lookup("W1AW").found);                 // nothing loaded: nothing found, and no crash
  CHECK(!cty.parse(""));
  CHECK(!cty.parse("this is not a country file"));
  CHECK(cty.parse(kCty));
  CHECK(cty.loaded());
  CHECK_EQ(cty.size(), static_cast<size_t>(14));
  {
    CountryInfo c = cty.lookup("dl1abc");
    CHECK(c.found);
    CHECK_EQ(c.name, std::string("Fed. Rep. of Germany"));
    CHECK_EQ(c.prefix, std::string("DL"));
    CHECK_EQ(c.continent, std::string("EU"));
    CHECK_EQ(c.cqZone, 14);
    CHECK_EQ(c.ituZone, 28);

    c = cty.lookup("K1ABC");                        // the shortest prefix there is
    CHECK_EQ(c.prefix, std::string("K"));
    CHECK_EQ(c.cqZone, 5);
    c = cty.lookup("K6XX");                         // a longer prefix with zones of its own
    CHECK_EQ(c.prefix, std::string("K"));
    CHECK_EQ(c.cqZone, 3);
    CHECK_EQ(c.ituZone, 6);
    c = cty.lookup("K6ZZZ");                        // a whole callsign goes before any prefix
    CHECK_EQ(c.cqZone, 5);
    CHECK_EQ(cty.lookup("K6ZZZA").cqZone, 3);       // and is that callsign only
    CHECK_EQ(cty.lookup("KH6ABC").prefix, std::string("KH6"));   // the longest prefix wins
    CHECK_EQ(cty.lookup("KH6ABC").continent, std::string("OC"));
    CHECK_EQ(cty.lookup("K1HI").prefix, std::string("KH6"));
    CHECK_EQ(cty.lookup("KL7AA").prefix, std::string("KL"));
    CHECK_EQ(cty.lookup("VE7ABC").cqZone, 3);
    CHECK_EQ(cty.lookup("VO2AA").cqZone, 2);
    CHECK_EQ(cty.lookup("HC8N").prefix, std::string("HC8"));
    CHECK_EQ(cty.lookup("HC1AA").prefix, std::string("HC"));
    c = cty.lookup("R9XX");                         // a continent of its own
    CHECK_EQ(c.prefix, std::string("UA"));
    CHECK_EQ(c.continent, std::string("AS"));
    CHECK_EQ(c.cqZone, 17);
    CHECK_EQ(cty.lookup("R3AA").continent, std::string("EU"));

    // Strokes: the part that says where the station is decides.
    CHECK_EQ(cty.lookup("KH6/W1AW").prefix, std::string("KH6"));
    CHECK_EQ(cty.lookup("W1AW/KH6").prefix, std::string("KH6"));
    CHECK_EQ(cty.lookup("W1AW/P").prefix, std::string("K"));
    CHECK_EQ(cty.lookup("W1AW/QRP").prefix, std::string("K"));
    CHECK_EQ(cty.lookup("W1ABC/6").cqZone, 3);      // a call area: as W6ABC
    CHECK_EQ(cty.lookup("K6XX/1").cqZone, 5);
    CHECK_EQ(cty.lookup("KH6XX/W4").prefix, std::string("K"));   // named whole in the file
    CHECK_EQ(cty.lookup("IQ1QQ/9").prefix, std::string("IT9"));
    c = cty.lookup("DL1ABC/MM");                    // at sea: in no country
    CHECK(!c.found);
    CHECK(c.maritime);
    CHECK(cty.lookup("W1AW/AM").maritime);

    // The WAE list and the DXCC list.
    CHECK_EQ(cty.lookup("IT9ABC").prefix, std::string("IT9"));
    CHECK_EQ(cty.lookup("IT9ABC", false).prefix, std::string("I"));
    CHECK_EQ(cty.lookup("TA1AA").continent, std::string("EU"));
    CHECK_EQ(cty.lookup("TA1AA", false).continent, std::string("AS"));
    CHECK_EQ(cty.lookup("TA1AA", false).prefix, std::string("TA"));
    CHECK_EQ(cty.lookup("IQ1QQ/9", false).prefix, std::string("I"));

    CHECK(!cty.lookup("").found);
    CHECK(!cty.lookup("/").found);
    CHECK(!cty.lookup("XX9XX").found);              // in no country of this file
    CHECK(!cty.lookup("XX9XX").maritime);
    CHECK(!cty.lookup("12345").found);
  }
  {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("gtty-test-cty-" + std::to_string(getpid()));
    fs::create_directories(dir);
    { std::ofstream f(dir / "cty.dat", std::ios::binary); f << kCty; }
    { std::ofstream f(dir / "junk.dat"); f << "nothing of the kind\n"; }
    CountryFile file;
    std::string err;
    CHECK(file.load((dir / "cty.dat").string(), err));
    CHECK_EQ(file.size(), static_cast<size_t>(14));
    CHECK(!file.load((dir / "no-such-file").string(), err));
    CHECK(!err.empty());
    CHECK(!file.load((dir / "junk.dat").string(), err));
    CHECK(!file.loaded());                          // a failed load leaves nothing behind
    fs::remove_all(dir);
  }

  // ----------------------------------------------- states and provinces
  CHECK_EQ(contestQth("ca"), std::string("CA"));
  CHECK_EQ(contestQth("DC"), std::string("DC"));
  CHECK_EQ(contestQth("NWT"), std::string("NT"));
  CHECK_EQ(contestQth("PEI"), std::string("PE"));
  CHECK_EQ(contestQth("NF"), std::string("NL"));
  CHECK_EQ(contestQth("LB"), std::string("LB"));
  CHECK_EQ(contestQth("HI"), std::string(""));      // countries, not states
  CHECK_EQ(contestQth("AK"), std::string(""));
  CHECK_EQ(contestQth("DX"), std::string(""));
  CHECK_EQ(contestQth(""), std::string(""));

  // ----------------------------------------------- not scored
  {
    const std::vector<Qso> one = {qso("DL1ABC", "20m", "14 DX")};
    CHECK(!scoreContest("CQ-WW-RTTY", "N0CALL", one, CountryFile()).scored);   // no country file
    CHECK(!scoreContest("BARTG-RTTY", "N0CALL", one, cty).scored);             // a contest gtty does not know
    CHECK(!scoreContest("", "N0CALL", one, cty).scored);
    CHECK(!scoreContest("CQ-WW-RTTY", "XX9XX", one, cty).scored);              // my call is in no country
    ContestScore none = scoreContest("BARTG-RTTY", "N0CALL", one, cty);
    CHECK_EQ(none.perQso.size(), static_cast<size_t>(1));                      // still one entry for each QSO
    CHECK_EQ(none.total(), 0LL);
  }

  // ----------------------------------------------- CQ WW RTTY
  {
    const std::vector<Qso> log = {
        qso("W1AW", "20m", "05 CT"),      // 0 the same country: 1 point; country, zone 5, CT
        qso("VE3ABC", "20m", "04 ON"),    // 1 the same continent: 2; country, zone 4, ON
        qso("DL1ABC", "20m", "14 DX"),    // 2 another continent: 3; country, zone 14
        qso("DL2XYZ", "20m", "14 DX"),    // 3 3 points, nothing new
        qso("W1AW", "20m", "05 CT"),      // 4 a dupe
        qso("W1AW", "40m", "05 CT"),      // 5 another band: everything counts again
        qso("K6XX", "20m", "03 CA"),      // 6 zone 3 and CA
        qso("KH6ABC", "20m", "31 HI"),    // 7 Hawaii: a country and a zone, not a state
        qso("IT9ABC", "20m", "15 DX"),    // 8 Sicily is a country here
        qso("I2ABC", "20m", ""),          // 9 Italy is another; no zone typed: the file's 15, had already
        qso("DL1ABC/MM", "20m", "14"),    // 10 at sea: no points, and zone 14 was had
        qso("JA1AAA/MM", "20m", "25"),    // 11 at sea: zone 25 alone
        qso("N1ZZ", "20m", "05 XX"),      // 12 no such state
        qso("DL1ABC", "30m", "14 DX"),    // 13 not a contest band
        qso("XX9XX", "20m", "40 DX"),     // 14 in no country: the zone alone
    };
    const ContestScore s = scoreContest("CQ-WW-RTTY", "N0CALL", log, cty);
    CHECK(s.scored);
    CHECK_EQ(std::string(s.multNames[0]), std::string("countries"));
    CHECK_EQ(std::string(s.multNames[1]), std::string("zones"));
    CHECK_EQ(std::string(s.multNames[2]), std::string("states"));
    CHECK_EQ(s.perQso.size(), log.size());
    CHECK_EQ(s.perQso[0].points, 1);
    CHECK(s.perQso[0].mult[0] && s.perQso[0].mult[1] && s.perQso[0].mult[2]);
    CHECK_EQ(s.perQso[1].points, 2);
    CHECK(s.perQso[1].mult[0] && s.perQso[1].mult[1] && s.perQso[1].mult[2]);
    CHECK_EQ(s.perQso[2].points, 3);
    CHECK(s.perQso[2].mult[0] && s.perQso[2].mult[1] && !s.perQso[2].mult[2]);
    CHECK_EQ(s.perQso[2].country.prefix, std::string("DL"));
    CHECK_EQ(s.perQso[2].zone, 14);
    CHECK_EQ(s.perQso[3].points, 3);
    CHECK(!s.perQso[3].mult[0] && !s.perQso[3].mult[1]);
    CHECK(s.perQso[4].dupe && !s.perQso[4].counted);
    CHECK_EQ(s.perQso[4].points, 0);
    CHECK_EQ(s.perQso[5].points, 1);
    CHECK(s.perQso[5].mult[0] && s.perQso[5].mult[1] && s.perQso[5].mult[2]);
    CHECK(!s.perQso[6].mult[0] && s.perQso[6].mult[1] && s.perQso[6].mult[2]);
    CHECK_EQ(s.perQso[7].points, 3);                 // Hawaii is in Oceania
    CHECK(s.perQso[7].mult[0] && s.perQso[7].mult[1] && !s.perQso[7].mult[2]);
    CHECK(s.perQso[8].mult[0] && s.perQso[8].mult[1]);
    CHECK_EQ(s.perQso[8].country.prefix, std::string("IT9"));
    CHECK(s.perQso[9].mult[0] && !s.perQso[9].mult[1]);
    CHECK_EQ(s.perQso[9].zone, 15);
    CHECK_EQ(s.perQso[10].points, 0);
    CHECK(s.perQso[10].counted && !s.perQso[10].mult[0] && !s.perQso[10].mult[1]);
    CHECK(s.perQso[11].mult[1] && !s.perQso[11].mult[0]);
    CHECK_EQ(s.perQso[12].points, 1);
    CHECK(!s.perQso[12].mult[2]);
    CHECK(!s.perQso[13].counted && !s.perQso[13].dupe);
    CHECK_EQ(s.perQso[14].points, 0);
    CHECK(s.perQso[14].mult[1]);
    CHECK_EQ(s.dupes, 1);
    CHECK_EQ(s.qsos, 13);
    CHECK_EQ(s.points, 1 + 2 + 3 + 3 + 1 + 1 + 3 + 3 + 3 + 1);
    CHECK_EQ(s.mults[0], 7);    // 20 m: K VE DL KH6 IT9 I; 40 m: K
    CHECK_EQ(s.mults[1], 9);    // 20 m: 5 4 14 3 31 15 25 40; 40 m: 5
    CHECK_EQ(s.mults[2], 4);    // 20 m: CT ON CA; 40 m: CT
    CHECK_EQ(s.total(), 21LL * 20);

    // The same log from Germany: the points turn round.
    const ContestScore d = scoreContest("cq-ww-rtty", "DK0XX", log, cty);
    CHECK_EQ(d.perQso[0].points, 3);
    CHECK_EQ(d.perQso[2].points, 1);
    CHECK_EQ(d.perQso[8].points, 2);
  }

  // ----------------------------------------------- CQ WPX RTTY
  {
    const std::vector<Qso> log = {
        qso("W1AW", "20m", "001"),        // 0 the same country, high band: 1; W1
        qso("W1XX", "20m", "002"),        // 1 1, and W1 was had
        qso("VE3ABC", "20m", "003"),      // 2 the same continent: 2; VE3
        qso("DL1ABC", "20m", "004"),      // 3 another continent: 3; DL1
        qso("W1AW", "40m", "005"),        // 4 low band: 2, and no new prefix
        qso("VE3ABC", "80m", "006"),      // 5 4
        qso("DL1ABC", "40m", "007"),      // 6 6
        qso("DL1ABC", "40m", "008"),      // 7 a dupe
        qso("LX/DL1ABC", "15m", "009"),   // 8 in no country of this file: nothing
        qso("KH6/W1AW", "10m", "010"),    // 9 Hawaii: 3; KH6
        qso("DL1ABC", "17m", "011"),      // 10 not a contest band
    };
    const ContestScore s = scoreContest("CQ-WPX-RTTY", "N0CALL", log, cty);
    CHECK(s.scored);
    CHECK_EQ(std::string(s.multNames[0]), std::string("prefixes"));
    CHECK_EQ(std::string(s.multNames[1]), std::string(""));
    CHECK_EQ(s.perQso[0].points, 1);
    CHECK(s.perQso[0].mult[0]);
    CHECK(!s.perQso[1].mult[0]);
    CHECK_EQ(s.perQso[2].points, 2);
    CHECK_EQ(s.perQso[3].points, 3);
    CHECK_EQ(s.perQso[4].points, 2);
    CHECK(!s.perQso[4].mult[0]);
    CHECK_EQ(s.perQso[5].points, 4);
    CHECK_EQ(s.perQso[6].points, 6);
    CHECK(s.perQso[7].dupe);
    CHECK_EQ(s.perQso[8].points, 0);
    CHECK(!s.perQso[8].mult[0]);
    CHECK_EQ(s.perQso[9].points, 3);
    CHECK(s.perQso[9].mult[0]);
    CHECK(!s.perQso[10].counted);
    CHECK_EQ(s.points, 1 + 1 + 2 + 3 + 2 + 4 + 6 + 3);
    CHECK_EQ(s.mults[0], 4);    // W1 VE3 DL1 KH6
    CHECK_EQ(s.multTotal(), 4);
    CHECK_EQ(s.total(), 22LL * 4);
  }

  // ----------------------------------------------- ARRL RTTY Roundup
  {
    const std::vector<Qso> log = {
        qso("W1AW", "20m", "CT"),         // 0 a state
        qso("K1ABC", "20m", "CT"),        // 1 had
        qso("W1AW", "40m", "CT"),         // 2 another band: a point, and no multiplier (once, not once a band)
        qso("VE3ABC", "20m", "ON"),       // 3 a province
        qso("VY1AA", "20m", "YT"),        // 4 a territory
        qso("DL1ABC", "20m", "107"),      // 5 a DXCC entity
        qso("DL2XYZ", "15m", "12"),       // 6 had
        qso("KH6ABC", "20m", "33"),       // 7 Hawaii is an entity
        qso("KL7AA", "20m", "AK"),        // 8 so is Alaska, whatever it sends
        qso("IT9ABC", "20m", "5"),        // 9 Sicily is Italy on the DXCC list
        qso("I2ABC", "20m", "6"),         // 10 had
        qso("W1AW", "20m", "CT"),         // 11 a dupe
        qso("N1ZZ", "20m", "44"),         // 12 a W station that sent no state: the point alone
        qso("DL1ABC/MM", "20m", "9"),     // 13 at sea: the point alone
        qso("W3ZZ", "20m", "DC"),         // 14 the District of Columbia
    };
    const ContestScore s = scoreContest("ARRL-RTTY", "N0CALL", log, cty);
    CHECK(s.scored);
    CHECK_EQ(std::string(s.multNames[0]), std::string("states"));
    CHECK_EQ(std::string(s.multNames[1]), std::string("countries"));
    CHECK(s.perQso[0].mult[0] && !s.perQso[0].mult[1]);
    CHECK(!s.perQso[1].mult[0]);
    CHECK_EQ(s.perQso[2].points, 1);
    CHECK(!s.perQso[2].mult[0]);
    CHECK(s.perQso[3].mult[0] && s.perQso[4].mult[0]);
    CHECK(s.perQso[5].mult[1] && !s.perQso[5].mult[0]);
    CHECK(!s.perQso[6].mult[1]);
    CHECK(s.perQso[7].mult[1]);
    CHECK(s.perQso[8].mult[1] && !s.perQso[8].mult[0]);
    CHECK(s.perQso[9].mult[1]);
    CHECK_EQ(s.perQso[9].country.prefix, std::string("I"));
    CHECK(!s.perQso[10].mult[1]);
    CHECK(s.perQso[11].dupe);
    CHECK_EQ(s.perQso[12].points, 1);
    CHECK(!s.perQso[12].mult[0] && !s.perQso[12].mult[1]);
    CHECK_EQ(s.perQso[13].points, 1);
    CHECK(!s.perQso[13].mult[1]);
    CHECK(s.perQso[14].mult[0]);
    CHECK_EQ(s.points, 14);
    CHECK_EQ(s.mults[0], 4);    // CT ON YT DC
    CHECK_EQ(s.mults[1], 4);    // DL KH6 KL I
    CHECK_EQ(s.total(), 14LL * 8);
  }
  TEST_MAIN_END();
}
