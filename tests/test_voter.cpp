// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Decoder voting: alignment by character end time and confidence-weighted majority.
#include <memory>
#include <cmath>
#include <string>
#include <vector>

#include "core/modem/voter.h"
#include "check.h"

using namespace gtty;

int main() {
  Voter v;
  const double charSamples = 2000;
  v.configure(3, charSamples, 1500, BaudotVariant::ITA2, true);
  std::vector<uint8_t> codes;
  std::vector<int> agrees, totals;
  std::string text;
  v.onCode = [&](uint8_t c, float, int agree, int total) { codes.push_back(c); agrees.push_back(agree); totals.push_back(total); };
  v.onChar = [&](char c) { text.push_back(c); };

  // All three agree on 'A' (LTRS first so the decoder is in letters).
  v.add(0, {0x1f, true, 0.9f, 10000});
  v.add(1, {0x1f, true, 0.9f, 10150});
  v.add(2, {0x1f, true, 0.9f, 10300});
  v.add(0, {0x03, true, 0.9f, 12000});    // 'A'
  v.add(1, {0x03, true, 0.8f, 12100});
  v.add(2, {0x03, true, 0.7f, 12400});
  v.advance(12000);                        // the LTRS group has closed, the 'A' group has not
  CHECK_EQ(codes.size(), size_t(1));
  CHECK_EQ(codes[0], uint8_t(0x1f));
  v.advance(14000);
  CHECK_EQ(codes.size(), size_t(2));
  CHECK_EQ(codes[1], uint8_t(0x03));
  CHECK_EQ(agrees[1], 3); CHECK_EQ(totals[1], 3);
  CHECK_EQ(text, std::string("A"));

  // Two engines say 'B' (0x19), one a little surer says 'C' (0x0e): majority wins.
  v.add(0, {0x19, true, 0.8f, 14000});
  v.add(1, {0x19, true, 0.8f, 14050});
  v.add(2, {0x0e, true, 0.9f, 14200});
  v.advance(16000);
  CHECK_EQ(codes.back(), uint8_t(0x19));
  CHECK_EQ(agrees.back(), 2);
  CHECK_EQ(text, std::string("AB"));
  // Two that are half sure do not outvote one that is sure (the vote goes by the cube
  // of the confidence).
  {
    Voter w;
    w.configure(3, charSamples, 1500, BaudotVariant::ITA2, true);
    std::string got;
    w.onChar = [&](char c) { got.push_back(c); };
    for (int s = 0; s < 3; ++s) w.add(s, {0x1f, true, 0.9f, uint64_t(10000 + 100 * s)});
    w.add(0, {0x19, true, 0.5f, 12000});
    w.add(1, {0x19, true, 0.5f, 12050});
    w.add(2, {0x0e, true, 0.9f, 12200});     // 'C'
    for (int s = 0; s < 3; ++s) w.add(s, {0x03, true, 0.9f, uint64_t(14000 + 100 * s)});
    w.advance(20000);
    CHECK_EQ(got, std::string("CA"));
  }

  // One engine misses a character entirely; the other two still decide it.
  v.add(0, {0x0e, true, 0.6f, 16000});
  v.add(2, {0x0e, true, 0.6f, 16300});
  v.advance(18000);
  CHECK_EQ(text, std::string("ABC"));
  CHECK_EQ(totals.back(), 2);

  // A lone weak (squelched) opinion is dropped; a lone confident one is kept, once a
  // decision that more than one engine stands behind has followed it.
  v.add(1, {0x09, true, 0.0f, 18000});     // 'D' with zero confidence
  v.advance(20000);
  CHECK_EQ(text, std::string("ABC"));
  v.add(1, {0x09, true, 0.8f, 20000});
  v.advance(22000);
  CHECK_EQ(text, std::string("ABC"));      // held: one of three, 0.27

  // In figures, a digit is likelier than a sign that is hardly ever sent: of two engines
  // equally sure, the one that reads the digit is believed. All of them reading the
  // sign print it.
  {
    Voter w;
    w.configure(2, charSamples, 1500, BaudotVariant::ITA2, true);
    std::string got;
    w.onChar = [&](char c) { got.push_back(c); };
    auto both = [&](uint8_t code, uint64_t at) { w.add(0, {code, true, 0.8f, at}); w.add(1, {code, true, 0.8f, at + 100}); };
    both(0x1b, 10000);                       // FIGS
    w.add(0, {0x17, true, 0.8f, 12000});     // '1'
    w.add(1, {0x0e, true, 0.8f, 12100});     // ':'
    both(0x0e, 14000);                       // ':' from both
    both(0x1b, 16000);
    w.add(0, {0x0e, true, 0.8f, 18000});     // the same two the other way round
    w.add(1, {0x17, true, 0.8f, 18100});
    both(0x13, 20000);                       // '2'
    w.advance(30000);
    CHECK_EQ(got, std::string("1:12 "));     // and the space that ends a transmission
  }

  // Two characters from the same engine close together open separate groups.
  v.add(0, {0x01, true, 0.9f, 24000});     // 'E'
  v.add(0, {0x01, true, 0.9f, 24900});     // next 'E' (within half a char of the first: still separate)
  v.add(1, {0x01, true, 0.9f, 24100});
  v.add(1, {0x01, true, 0.9f, 25000});
  v.advance(27000);
  CHECK_EQ(text, std::string("ABCDEE"));

  // Engines excluded from voting are ignored.
  v.setVoting(2, false);
  v.add(2, {0x1b, true, 0.9f, 30000});     // FIGS from the excluded engine
  v.advance(31000);
  CHECK_EQ(text, std::string("ABCDEE"));

  // An engine with a weight of three decides against two others that agree, unless they
  // are much surer than it is; its silence takes nothing from what the others agree on.
  // What it reads alone, without being sure of it, waits for a sound decision to follow.
  {
    Voter w;
    w.configure(3, charSamples, 1500, BaudotVariant::ITA2, true);
    w.setWeight(2, 3.f);
    std::string out;
    std::vector<float> strengths;
    w.onChar = [&](char c) { out.push_back(c); strengths.push_back(w.lastStrength()); };
    for (int s = 0; s < 3; ++s) w.add(s, {0x1f, true, 0.9f, 10000});   // LTRS: a transmission begins
    w.add(0, {0x19, true, 0.6f, 12000});     // 'B'
    w.add(1, {0x19, true, 0.6f, 12050});
    w.add(2, {0x0e, true, 0.6f, 12100});     // 'C' from the heavy engine: 1.8 against 1.2
    w.add(0, {0x19, true, 0.9f, 14000});     // 'B' again, both sure of it
    w.add(1, {0x19, true, 0.9f, 14050});
    w.add(2, {0x0e, true, 0.3f, 14100});     // the heavy engine in doubt: 0.9 against 1.8
    w.add(0, {0x09, true, 0.9f, 16000});     // 'D': the heavy engine says nothing
    w.add(1, {0x09, true, 0.9f, 16050});
    w.add(2, {0x01, true, 0.5f, 18000});     // 'E': only the heavy engine reads it (a fade)
    w.advance(21000);
    CHECK_EQ(out, std::string("CBD"));       // 'E' is held: it may be noise after the end
    for (int s = 0; s < 3; ++s) w.add(s, {0x0d, true, 0.9f, 20000});   // 'F': the signal is back
    w.advance(23000);
    CHECK_EQ(out, std::string("CBDEF"));
    CHECK(strengths.size() == 5 && std::fabs(strengths[2] - 0.6f) < 0.01f);   // two of three at 0.9, as without weights
    CHECK(strengths.size() == 5 && std::fabs(strengths[3] - 0.3f) < 0.01f);   // 3 x 0.5 of a total weight of 5
    w.add(2, {0x01, true, 0.9f, 22000});     // sure of it (2.7 of 5): printed at once, alone or not
    w.advance(25000);
    CHECK_EQ(out, std::string("CBDEFE"));
  }

  // The gate, with engines 0 and 1 as one witness (two matched filters) and 2 as another
  // (the correlator), as the receiver sets them up.
  auto gated = [&](std::string& out) {
    auto g = std::make_unique<Voter>();
    g->configure(3, charSamples, 1500, BaudotVariant::ITA2, true);
    g->setWitness(1, 0);
    g->onChar = [&out](char ch) { out.push_back(ch); };
    return g;
  };
  auto all = [&](Voter& g, uint8_t code, uint64_t at, float conf = 0.85f) {
    for (int e = 0; e < 3; ++e) g.add(e, {code, true, conf, at + 100 * e});
  };
  // A carrier coming up in the middle of a character: the two matched filters print the
  // same wrong character, sure of it, and the correlator another. One witness does not
  // start a transmission, so it is not printed; what all three then read is.
  {
    std::string out;
    auto g = gated(out);
    g->add(0, {0x1c, true, 0.64f, 10000});   // 'M'
    g->add(1, {0x1c, true, 0.63f, 10100});
    g->add(2, {0x15, true, 0.41f, 10200});
    all(*g, 0x1f, 12000);
    all(*g, 0x03, 14000);                    // 'A'
    g->advance(17000);
    CHECK_EQ(out, std::string("A"));
  }
  // After a transmission: the noise the matched filters print is held back as doubtful,
  // and a chance agreement between the two of them does not let it out. When nothing
  // sound has come for a while the transmission is over: the noise is dropped and one
  // space sets the next transmission apart.
  {
    std::string out;
    auto g = gated(out);
    all(*g, 0x1f, 10000);
    all(*g, 0x03, 12000);                    // 'A'
    g->add(0, {0x19, true, 0.2f, 14000});    // 'B' and 'C': noise, the engines apart
    g->add(1, {0x0e, true, 0.2f, 14100});
    g->add(0, {0x09, true, 0.37f, 16000});   // 'D': noise the two happen to agree on
    g->add(1, {0x09, true, 0.36f, 16100});
    g->advance(19000);
    CHECK_EQ(out, std::string("A"));         // still waiting to see what follows
    g->advance(30000);
    CHECK_EQ(out, std::string("A "));
    g->advance(60000);
    CHECK_EQ(out, std::string("A "));        // one space, however long the gap
    all(*g, 0x1f, 62000);
    all(*g, 0x01, 64000);                    // 'E'
    g->advance(67000);
    CHECK_EQ(out, std::string("A E"));
  }
  // A transmission that ends in a fade: its last characters are weak, but the witnesses
  // agree on them, so they are printed when it is over. A weak one they differ on is not.
  {
    std::string out;
    auto g = gated(out);
    all(*g, 0x1f, 10000);
    all(*g, 0x03, 12000);                    // 'A'
    all(*g, 0x19, 14000, 0.15f);             // 'B', faded, all agree
    g->add(0, {0x0e, true, 0.15f, 16000});   // 'C' against 'D', faded
    g->add(2, {0x09, true, 0.15f, 16100});
    g->advance(40000);
    CHECK_EQ(out, std::string("AB "));
  }
  // A doubtful character inside a transmission is printed once a sound one follows.
  {
    std::string out;
    auto g = gated(out);
    all(*g, 0x1f, 10000);
    all(*g, 0x03, 12000);
    g->add(0, {0x19, true, 0.15f, 14000});   // 'B', weak, and one engine missed it
    g->add(2, {0x19, true, 0.15f, 14100});
    all(*g, 0x0e, 16000);                    // 'C'
    g->advance(19000);
    CHECK_EQ(out, std::string("ABC"));
  }
  // Without the second witness (the correlator switched off) the two matched filters
  // count as one each, as before, and can start a transmission between them.
  {
    std::string out;
    auto g = gated(out);
    g->setVoting(2, false);
    g->add(0, {0x1f, true, 0.85f, 10000});
    g->add(1, {0x1f, true, 0.85f, 10100});
    g->add(0, {0x03, true, 0.85f, 12000});
    g->add(1, {0x03, true, 0.85f, 12100});
    g->advance(15000);
    CHECK_EQ(out, std::string("A"));
  }
  // The same with the ML engine as a fourth, four times as heavy, as the receiver has it.
  auto four = [&](std::string& out) {
    auto g = std::make_unique<Voter>();
    g->configure(4, charSamples, 1500, BaudotVariant::ITA2, true);
    g->setWitness(1, 0);
    g->setWeight(3, 4.f);
    g->onChar = [&out](char ch) { out.push_back(ch); };
    return g;
  };
  auto all4 = [&](Voter& g, uint8_t code, uint64_t at, float conf = 0.85f) {
    for (int e = 0; e < 4; ++e) g.add(e, {code, true, conf, at + 100 * e});
  };
  // After a transmission the ML engine goes on reading for a few characters, alone and
  // half sure (0.25 to 0.5 on simulated contest traffic). They are held, and dropped when
  // the transmission is over.
  {
    std::string out;
    auto g = four(out);
    all4(*g, 0x1f, 10000);
    all4(*g, 0x03, 12000);                   // 'A'
    g->add(3, {0x19, true, 0.43f, 14000});   // 'B', 'C', 'D' from the noise
    g->add(3, {0x0e, true, 0.24f, 16000});
    g->add(3, {0x09, true, 0.38f, 18000});
    g->advance(40000);
    CHECK_EQ(out, std::string("A "));
  }
  // In a fade it is the same engine, alone and half sure, but the signal comes back:
  // what it read is printed then.
  {
    std::string out;
    auto g = four(out);
    all4(*g, 0x1f, 10000);
    all4(*g, 0x03, 12000);
    g->add(3, {0x19, true, 0.43f, 14000});
    g->add(3, {0x0e, true, 0.38f, 16000});
    g->advance(18500);
    CHECK_EQ(out, std::string("A"));
    all4(*g, 0x09, 18000);
    g->advance(21000);
    CHECK_EQ(out, std::string("ABCD"));
  }
  // The ML engine alone does not start a transmission, however sure it is.
  {
    std::string out;
    auto g = four(out);
    g->add(3, {0x03, true, 0.95f, 10000});
    g->advance(13000);
    CHECK_EQ(out, std::string(""));
  }
  // finish(): the input has ended before the slower engines reported the last character.
  // They are late, not silent, so what the faster ones read stands as firmly as they
  // read it (and the receiver does not take it for noise after the transmission).
  {
    std::string out;
    std::vector<float> strengths;
    auto g = four(out);
    g->onChar = [&](char ch) { out.push_back(ch); strengths.push_back(g->lastStrength()); };
    all4(*g, 0x1f, 10000);
    all4(*g, 0x03, 12000);
    g->advance(13600);
    g->add(0, {0x19, true, 0.9f, 14000});    // 'B' from the two matched filters only
    g->add(1, {0x19, true, 0.9f, 14100});
    g->finish();
    CHECK_EQ(out, std::string("AB"));
    CHECK(strengths.size() == 2 && std::fabs(strengths[1] - 0.9f) < 0.01f);
  }
  TEST_MAIN_END();
}
