// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The CW receive decoder (issue #157) on signals made by the CW ID's own keyed tone.
#include <cmath>
#include <random>
#include <string>
#include <vector>

#include "core/modem/cw.h"
#include "core/events.h"
#include "core/modem/cw_demod.h"
#include "core/receiver.h"
#include "check.h"

using namespace gtty;

namespace {

constexpr double kFs = 12000.0;

// `text` keyed at `wpm` on `toneHz`, with `leadSec` of nothing before it and `tailSec` after.
std::vector<float> keyed(const std::string& text, double wpm, double toneHz, float amp = 0.3f,
                         double leadSec = 1.0, double tailSec = 3.0) {
  CwTone t;
  auto el = morseElements(text, wpm);
  t.prepare(el, kFs, toneHz, amp);
  std::vector<float> out(static_cast<size_t>(leadSec * kFs), 0.f);
  const size_t n = static_cast<size_t>(cwDuration(el) * kFs) + 1;
  const size_t at = out.size();
  out.resize(at + n + static_cast<size_t>(tailSec * kFs), 0.f);
  t.generate(out.data() + at, n);
  return out;
}

// A prosign the CW ID's table does not have, from its dots and dashes, after a word gap.
std::vector<float> keyedCode(const std::string& code, double wpm, double toneHz, float amp, double tailSec) {
  const double dit = 1.2 / wpm;
  std::vector<CwElement> el{{false, 7 * dit}};
  for (size_t i = 0; i < code.size(); ++i) {
    el.push_back({true, (code[i] == '-' ? 3 : 1) * dit});
    if (i + 1 < code.size()) el.push_back({false, dit});
  }
  CwTone t;
  t.prepare(el, kFs, toneHz, amp);
  const size_t n = static_cast<size_t>(cwDuration(el) * kFs) + 1;
  std::vector<float> out(n + static_cast<size_t>(tailSec * kFs), 0.f);
  t.generate(out.data(), n);
  return out;
}

void addNoise(std::vector<float>& x, float rms, unsigned seed) {
  std::mt19937 rng(seed);
  std::normal_distribution<float> g(0.f, rms);
  for (float& v : x) v += g(rng);
}

struct Run {
  CwDemod d;
  std::string text;
  explicit Run(const CwConfig& c = CwConfig{}) : d(c) {
    d.onChar = [this](char ch) { text.push_back(ch); };
  }
  void feed(const std::vector<float>& x, size_t chunk = 512) {
    for (size_t i = 0; i < x.size(); i += chunk) d.process(x.data() + i, std::min(chunk, x.size() - i));
  }
};

std::string decode(const std::vector<float>& x, const CwConfig& c = CwConfig{}, size_t chunk = 512) {
  Run r(c);
  r.feed(x, chunk);
  r.d.finish();
  return r.text;
}

bool has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

// The receiver's text by slot, and its last status.
struct Rx {
  EventQueue q;
  Receiver rx{nullptr, &q};
  std::vector<std::string> text;
  DemodStatus status;
  void feed(const std::vector<float>& x) {
    for (size_t i = 0; i < x.size(); i += 1024) {
      rx.processSamples(x.data() + i, std::min<size_t>(1024, x.size() - i), kFs);
      drain();
    }
  }
  void drain() {
    Event e;
    while (q.pop(e)) {
      if (auto* t = std::get_if<RxTextEvent>(&e)) {
        if (static_cast<size_t>(t->slot) >= text.size()) text.resize(t->slot + 1);
        text[t->slot] += t->text;
      } else if (auto* s = std::get_if<DemodStatusEvent>(&e)) {
        status = s->status;
      }
    }
  }
  std::string primary() {
    drain();
    const size_t slot = static_cast<size_t>(rx.primarySlot());
    return slot < text.size() ? text[slot] : std::string();
  }
  std::string others() {   // what the RTTY engines printed
    drain();
    std::string out;
    for (size_t i = 0; i < text.size(); ++i)
      if (i != static_cast<size_t>(rx.primarySlot())) out += text[i];
    return out;
  }
};

const char* kMsg = "CQ CQ CQ DE W1AW W1AW W1AW PSE K";

}  // namespace

int main() {
  // A clean signal on the tone, across the speeds heard on the air. A little noise under
  // it: a receiver is never silent, and the engine measures its signals against the noise.
  for (double wpm : {12.0, 18.0, 25.0, 32.0, 40.0}) {
    auto x = keyed(kMsg, wpm, 700);
    addNoise(x, 0.003f, 1);
    const std::string t = decode(x);
    if (!has(t, "CQ CQ CQ DE W1AW W1AW W1AW PSE K")) std::fprintf(stderr, "%.0f WPM: \"%s\"\n", wpm, t.c_str());
    CHECK(has(t, "CQ CQ CQ DE W1AW W1AW W1AW PSE K"));
  }

  // The same audio in chunks of any size reads the same.
  {
    auto x = keyed(kMsg, 22, 700);
    addNoise(x, 0.003f, 2);
    const std::string whole = decode(x, CwConfig{}, x.size());
    CHECK(has(whole, "DE W1AW W1AW W1AW PSE K"));
    for (size_t chunk : {size_t(1), size_t(7), size_t(64), size_t(333), size_t(2048), size_t(48000)})
      CHECK_EQ(decode(x, CwConfig{}, chunk), whole);
  }

  // The speed is reported, and where the station is against the tone.
  {
    CwConfig c;
    c.toneHz = 700;
    Run r(c);
    auto x = keyed("VVV VVV DE W1AW W1AW TEST TEST TEST", 20, 720, 0.3f, 1.0, 0.0);
    addNoise(x, 0.003f, 3);
    r.feed(x);
    const DemodStatus st = r.d.status();
    CHECK(std::fabs(st.wpm - 20) < 2);
    CHECK(std::fabs(st.afcOffsetHz - 20) < 5);
    CHECK(st.quality > 0.5f);
    CHECK(st.chars > 10);
  }

  // Two stations 300 Hz apart: the one on the tone is read, the other is not, and
  // retuning picks the other up.
  {
    auto a = keyed("CQ CQ DE K1ABC K1ABC K1ABC K", 20, 600);
    auto b = keyed("CQ TEST N6XYZ N6XYZ TEST TEST", 26, 900);
    std::vector<float> x(std::max(a.size(), b.size()), 0.f);
    for (size_t i = 0; i < a.size(); ++i) x[i] += a[i];
    for (size_t i = 0; i < b.size(); ++i) x[i] += b[i];
    addNoise(x, 0.003f, 4);
    CwConfig c;
    c.toneHz = 600;
    const std::string ta = decode(x, c);
    CHECK(has(ta, "K1ABC K1ABC"));
    CHECK(!has(ta, "N6XYZ"));
    c.toneHz = 905;
    const std::string tb = decode(x, c);
    CHECK(has(tb, "N6XYZ N6XYZ"));
    CHECK(!has(tb, "K1ABC"));
    // Tuned between them, out of the AFC range of both: nothing.
    c.toneHz = 750;
    CHECK_EQ(decode(x, c), std::string());
    // Without AFC the station has to be on the tone.
    c.toneHz = 630;
    CHECK(has(decode(x, c), "K1ABC K1ABC"));
    c.afc = false;
    CHECK_EQ(decode(x, c), std::string());
  }

  // Noise alone prints nothing to speak of: ten minutes of it, and of digital silence.
  {
    std::vector<float> x(static_cast<size_t>(600 * kFs), 0.f);
    CHECK_EQ(decode(x), std::string());
    addNoise(x, 0.05f, 5);
    const std::string t = decode(x);
    if (!t.empty()) std::fprintf(stderr, "noise printed %zu: \"%s\"\n", t.size(), t.c_str());
    CHECK(t.size() <= 10);
  }

  // Clicks and bursts (static, a relay, a carrier coming up) are no avalanche of characters.
  {
    std::vector<float> x(static_cast<size_t>(120 * kFs), 0.f);
    addNoise(x, 0.02f, 6);
    std::mt19937 rng(7);
    std::uniform_int_distribution<size_t> where(0, x.size() - 4000);
    for (int i = 0; i < 200; ++i) {   // clicks of a millisecond
      const size_t at = where(rng);
      for (size_t k = 0; k < 12; ++k) x[at + k] += (k % 2 ? 0.8f : -0.8f);
    }
    for (int i = 0; i < 12; ++i) {    // bursts of tone, a quarter of a second each
      const size_t at = where(rng);
      for (size_t k = 0; k < 3000; ++k) x[at + k] += 0.3f * static_cast<float>(std::sin(2 * M_PI * 700 * k / kFs));
    }
    const std::string t = decode(x);
    if (t.size() > 36) std::fprintf(stderr, "glitches printed %zu: \"%s\"\n", t.size(), t.c_str());
    CHECK(t.size() <= 36);   // a burst of tone is a dit or a dah, and no more than that
  }

  // reset() in the middle of a character: what was begun is not finished afterwards.
  {
    Run r;
    auto x = keyed("TEST TEST TEST TEST TEST 0", 20, 700, 0.3f, 1.0, 0.0);
    addNoise(x, 0.003f, 8);
    x.resize(x.size() - static_cast<size_t>(0.25 * kFs));   // cut inside the last figure
    r.feed(x);
    r.d.reset();
    r.text.clear();
    std::vector<float> quiet(static_cast<size_t>(20 * kFs), 0.f);
    addNoise(quiet, 0.003f, 9);
    r.feed(quiet);
    r.d.finish();
    CHECK_EQ(r.text, std::string());
  }

  // finish() prints what was held back, once, and nothing of it comes again.
  {
    Run r;
    auto x = keyed("W1AW DE K1ABC K1ABC UR 599 599 BK", 24, 700, 0.3f, 1.0, 0.05);
    addNoise(x, 0.003f, 10);
    r.feed(x);
    r.d.finish();
    CHECK(has(r.text, "UR 599 599 BK"));
    const std::string before = r.text;
    std::vector<float> quiet(static_cast<size_t>(20 * kFs), 0.f);
    addNoise(quiet, 0.003f, 11);
    r.feed(quiet);
    r.d.finish();
    CHECK_EQ(r.text, before);
  }

  // Prosigns are spelled out, and a pause between transmissions starts a new line.
  {
    auto a = keyed("K1ABC DE W1AW +", 20, 700, 0.3f, 1.0, 8.0);
    auto b = keyed("W1AW DE K1ABC TU", 20, 700, 0.3f, 0.0, 0.0);
    auto sk = keyedCode("...-.-", 20, 700, 0.3f, 3.0);
    a.insert(a.end(), b.begin(), b.end());
    a.insert(a.end(), sk.begin(), sk.end());
    addNoise(a, 0.003f, 12);
    const std::string t = decode(a);
    if (!has(t, "<AR>") || !has(t, "<SK>")) std::fprintf(stderr, "prosigns: \"%s\"\n", t.c_str());
    CHECK(has(t, "K1ABC DE W1AW <AR> \nW1AW DE K1ABC TU <SK>"));
  }

  // The squelch keeps a weak station out and lets a strong one through.
  {
    auto x = keyed(kMsg, 20, 700, 0.02f);
    addNoise(x, 0.02f, 13);   // about 12 dB in 50 Hz
    CwConfig c;
    CHECK(has(decode(x, c), "W1AW"));
    c.squelch = 0.9f;
    CHECK_EQ(decode(x, c), std::string());
  }

  // ------------------------------------------------------------ in the receiver
  // CW prints in the primary pane, and the RTTY engines and their vote stay out of it.
  {
    Rx r;
    CwConfig c = r.rx.cwConfig();
    c.toneHz = 800;
    r.rx.configureCw(c);
    r.rx.setMode(RxMode::Cw);
    auto x = keyed(kMsg, 24, 800);
    addNoise(x, 0.003f, 20);
    r.feed(x);
    CHECK(r.status.wpm > 20 && r.status.wpm < 28);
    r.rx.finish();
    CHECK(has(r.primary(), "CQ CQ CQ DE W1AW W1AW W1AW PSE K"));
    CHECK_EQ(r.others(), std::string());
  }

  // The other modes are as they were: a CW signal prints nothing in PSK31, and the mode
  // changed in the middle of a transmission takes nothing of it along, either way.
  {
    Rx r;
    r.rx.setMode(RxMode::Cw);
    auto x = keyed("TEST TEST TEST TEST TEST TEST TEST TEST", 20, 700, 0.3f, 1.0, 0.0);
    addNoise(x, 0.003f, 21);
    const size_t half = x.size() / 2;
    r.feed(std::vector<float>(x.begin(), x.begin() + static_cast<long>(half)));
    r.rx.setMode(RxMode::Psk31);
    r.text.clear();
    r.feed(std::vector<float>(x.begin() + static_cast<long>(half), x.end()));
    r.rx.finish();
    CHECK_EQ(r.primary(), std::string());
    r.rx.setMode(RxMode::Cw);       // back in CW after the station has gone
    std::vector<float> quiet(static_cast<size_t>(15 * kFs), 0.f);
    addNoise(quiet, 0.003f, 22);
    r.feed(quiet);
    r.rx.finish();
    CHECK_EQ(r.primary(), std::string());
  }

  // Keying the transmitter: what was read is printed at once, nothing is read from the
  // time on the air, and nothing of the transmission before is printed afterwards.
  {
    Rx r;
    r.rx.setMode(RxMode::Cw);
    auto x = keyed("N0CALL DE W1AW UR 599 599 BK", 22, 700, 0.3f, 1.0, 0.0);
    addNoise(x, 0.003f, 23);
    x.resize(x.size() - static_cast<size_t>(0.2 * kFs));   // keyed over the end of the K
    r.feed(x);
    r.rx.setMuted(true);
    auto own = keyed("W1AW DE N0CALL TU 599 599", 22, 700, 0.5f, 0.0, 0.0);   // our own signal in the receiver
    r.feed(std::vector<float>(own.begin(), own.begin() + 2048));
    const std::string atKeying = r.primary();
    CHECK(has(atKeying, "N0CALL DE W1AW UR 599 599 B"));
    r.feed(own);
    CHECK_EQ(r.primary(), atKeying);
    r.rx.setMuted(false);
    std::vector<float> quiet(static_cast<size_t>(15 * kFs), 0.f);
    addNoise(quiet, 0.003f, 24);
    r.feed(quiet);
    r.rx.finish();
    CHECK_EQ(r.primary(), atKeying);
  }

  TEST_MAIN_END();
}
