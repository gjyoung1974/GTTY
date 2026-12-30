// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Olivia: the block code against vectors from fldigi, the modulator and the demodulator
// on simulated signals in every mode, and the receiver's Olivia modes.
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

#include "check.h"
#include "core/dsp/signal_center.h"
#include "core/dsp/spectrum.h"
#include "core/log/adif.h"
#include "core/modem/olivia.h"
#include "core/modem/olivia_demod.h"
#include "core/modem/olivia_modulator.h"
#include "core/transmitter.h"
#include "rtty_sim.h"

using namespace gtty;

namespace {

// What the modulator sends for `text`, with half a second of silence before it and
// `tailSeconds` after it.
std::vector<float> modulateOlivia(const std::string& text, const olivia::Params& p, double centerHz, double fs,
                                  double tailSeconds, bool edgeTones = true, bool reverse = false) {
  OliviaModulator m(fs);
  m.setParams(p);
  m.setReverse(reverse);
  m.setCarrier(centerHz);
  m.setAmplitude(1.f);
  m.setEdgeTones(edgeTones);
  for (unsigned char c : text) m.queueChar(c);
  std::vector<float> out(static_cast<size_t>(fs * 0.5), 0.f), buf(480);
  do {
    m.generate(buf.data(), buf.size());
    out.insert(out.end(), buf.begin(), buf.end());
  } while (m.busy() || m.pending() > 0);
  out.insert(out.end(), static_cast<size_t>(fs * tailSeconds), 0.f);
  return out;
}

// Long enough after a transmission for the blocks held back to come out.
double holdTail(const olivia::Params& p) { return 2.5 * p.blockSeconds() + 0.5; }

std::string decodeOlivia(const std::vector<float>& x, double fs, const OliviaConfig& cfg, DemodStatus* st = nullptr,
                         bool finish = false) {
  OliviaDemod d(cfg);
  std::string out;
  d.onChar = [&](char c) { out.push_back(c); };
  Resampler rs(fs, cfg.sampleRate);
  std::vector<float> y;
  rs.process(x.data(), x.size(), y);
  for (size_t pos = 0; pos < y.size(); pos += 2048) d.process(y.data() + pos, std::min<size_t>(2048, y.size() - pos));
  if (st) *st = d.status();
  if (finish) d.finish();
  return out;
}

std::string receiverText(Receiver& rx, EventQueue& q, const std::vector<float>& x, double fs) {
  for (size_t pos = 0; pos < x.size(); pos += 4096) rx.processSamples(x.data() + pos, std::min<size_t>(4096, x.size() - pos), fs);
  rx.flushEvents();
  std::string out;
  Event e;
  while (q.pop(e))
    if (auto* t = std::get_if<RxTextEvent>(&e); t && t->slot == rx.primarySlot()) out += t->text;
  return out;
}

OliviaConfig configFor(const olivia::Params& p, double centerHz) {
  OliviaConfig c;
  c.tones = p.tones;
  c.bandwidthHz = p.bandwidthHz;
  c.contestia = p.contestia;
  c.centerHz = centerHz;
  return c;
}

}  // namespace

int main() {
  // The block code. The two vectors are what fldigi 4.2.13's encoder gives.
  {
    const uint8_t cq8[64] = {5, 4, 7, 2, 7, 7, 7, 5, 7, 4, 6, 7, 2, 2, 6, 1, 4, 3, 5, 6, 0, 2, 0, 4, 0, 1, 1, 6, 6, 6, 4, 6,
                             4, 2, 0, 7, 4, 5, 5, 2, 7, 7, 3, 3, 6, 5, 6, 0, 6, 2, 7, 7, 1, 0, 7, 6, 7, 1, 5, 5, 1, 2, 6, 0};
    const uint8_t de32[64] = {7,  2,  17, 0,  11, 31, 15, 29, 13, 31, 8,  11, 14, 8,  22, 24, 4,  29, 5,  17, 11, 1,
                              11, 20, 12, 13, 23, 27, 4,  27, 30, 1,  2,  20, 0,  22, 13, 22, 0,  4,  14, 30, 12, 5,
                              19, 22, 16, 10, 9,  17, 13, 9,  18, 12, 7,  11, 9,  15, 3,  8,  9,  17, 16, 0};
    uint8_t sym[64];
    olivia::encodeBlock(reinterpret_cast<const uint8_t*>("CQ "), 3, sym);
    CHECK(std::memcmp(sym, cq8, 64) == 0);
    olivia::encodeBlock(reinterpret_cast<const uint8_t*>("de W1"), 5, sym);
    CHECK(std::memcmp(sym, de32, 64) == 0);

    // Every character, at every place in a block, comes back; from any starting symbol of
    // the ring the soft values are kept in; and with a fifth of the symbols wrong.
    for (int bits = 1; bits <= olivia::kMaxBitsPerSymbol; ++bits) {
      int wrong = 0;
      for (int c = 0; c < 128; ++c) {
        uint8_t in[olivia::kMaxBitsPerSymbol];
        for (int i = 0; i < bits; ++i) in[i] = static_cast<uint8_t>((c + 37 * i) & 127);
        olivia::encodeBlock(in, bits, sym);
        const int start = (c * 7) % 64;
        std::vector<float> soft(64 * bits);
        for (int t = 0; t < 64; ++t)
          for (int b = 0; b < bits; ++b) {
            float v = (sym[t] >> b) & 1 ? -1.f : 1.f;
            if (t % 5 == 0) v = -v;   // every fifth symbol has all its bits wrong
            soft[((start + t) % 64) * bits + b] = v;
          }
        olivia::BlockResult r;
        olivia::decodeBlock(soft.data(), start, bits, r);
        if (std::memcmp(r.chars, in, bits) != 0) ++wrong;
        CHECK(r.score > 3.5f);   // well clear of what noise scores
      }
      CHECK_EQ(wrong, 0);
    }
    // The Gray code: neighbouring tones are one bit apart, and it has an inverse.
    for (unsigned k = 0; k < 256; ++k) {
      CHECK_EQ(olivia::grayInverse(olivia::gray(k)), k);
      if (k > 0) CHECK_EQ(__builtin_popcount(olivia::gray(k) ^ olivia::gray(k - 1)), 1);
    }
    // The transform: a Walsh function in, one value out.
    float v[64];
    for (int t = 0; t < 64; ++t) v[t] = __builtin_parity(21u & ~static_cast<unsigned>(t) & 63u) ? -1.f : 1.f;
    olivia::hadamard(v, 64);
    for (int j = 0; j < 64; ++j) CHECK_EQ(v[j], j == 21 ? 64.f : 0.f);
  }

  // The modes' numbers.
  {
    olivia::Params p{8, 250};
    CHECK_EQ(p.bitsPerSymbol(), 3);
    CHECK_EQ(p.baud(), 31.25);
    CHECK_EQ(p.blockSeconds(), 2.048);
    CHECK_EQ(p.toneHz(1500, 0), 1500 - 109.375);   // half a spacing inside the band edge
    CHECK_EQ(p.toneHz(1500, 7), 1500 + 109.375);
    CHECK_EQ((olivia::Params{32, 1000}).bitsPerSymbol(), 5);
    int n = 0, nc = 0;
    for (const auto& i : kModemTable) {
      if (i.kind != ModemKind::Olivia) continue;
      CHECK(isOlivia(i.mode) && isAudioMode(i.mode) && !isPsk(i.mode));
      CHECK_EQ(modemWidthHz(i.mode), static_cast<double>(i.bandwidthHz));
      const std::string by = std::to_string(i.tones) + "/" + std::to_string(i.bandwidthHz);
      if (i.variant) {   // Contestia: an ADIF mode (cut to eight letters) and no submodes
        ++nc;
        CHECK(isContestia(i.mode));
        CHECK(std::string(i.adifMode) == "CONTESTI");
        CHECK_EQ(std::string(i.name), "CONTESTIA " + by);
        CHECK_EQ(std::string(i.adifSubmode), std::string(""));
      } else {
        ++n;
        CHECK(!isContestia(i.mode));
        CHECK(std::string(i.adifMode) == "OLIVIA");
        CHECK_EQ(std::string(i.name), "OLIVIA " + by);
        CHECK_EQ(std::string(i.adifSubmode), std::string(i.name));
      }
    }
    CHECK_EQ(n, 7);
    CHECK_EQ(nc, 7);
    // fldigi's numbers for the modes (modem.get_id), from its globals.h.
    CHECK_EQ(modemInfo(ModemMode::Rtty).fldigiId, 110);
    CHECK_EQ(modemInfo(ModemMode::Psk31).fldigiId, 59);
    CHECK_EQ(modemInfo(ModemMode::Qpsk31).fldigiId, 72);
    CHECK_EQ(modemInfo(ModemMode::Olivia8_250).fldigiId, 98);
    CHECK_EQ(modemInfo(ModemMode::Contestia4_250).fldigiId, 4);
    for (const auto& a : kModemTable)
      for (const auto& b : kModemTable) CHECK(&a == &b || a.fldigiId != b.fldigiId);
    ModemMode m = ModemMode::Rtty;
    CHECK(modemFromName("olivia 8/250", m) && m == ModemMode::Olivia8_250);
    CHECK(modemFromName("OLIVIA-32/1K", m) && m == ModemMode::Olivia32_1000);
    CHECK(!modemFromName("OLIVIA", m));
    CHECK(modemFromName("contestia 8/250", m) && m == ModemMode::Contestia8_250);
    CHECK(modemFromName("Cont-16/1K", m) && m == ModemMode::Contestia16_1000);
    CHECK(isAudioMode(ModemMode::Psk31) && !isAudioMode(ModemMode::Rtty));
    CHECK_EQ(modemWidthHz(ModemMode::Psk63), 62.5);
  }

  const std::string text = "CQ CQ de W1AW W1AW pse k\r\nThe quick brown fox jumps over the lazy dog 0123456789 599 73!";
  const std::string brief = "CQ de W1AW k";

  // Every mode, clean, from the modulator to the demodulator.
  for (const auto& i : kModemTable) {
    if (i.kind != ModemKind::Olivia) continue;
    const olivia::Params p{i.tones, i.bandwidthHz, i.variant};
    const std::string want = i.variant ? "CQ DE W1AW K" : brief;   // Contestia has capitals only
    DemodStatus st;
    std::string got = decodeOlivia(modulateOlivia(brief, p, 1500, 12000, holdTail(p)), 12000, configFor(p, 1500), &st);
    if (got != want) std::fprintf(stderr, "%s: got \"%s\"\n", i.name, got.c_str());
    CHECK(got == want);   // nothing before it, nothing after it
    CHECK_EQ(st.chars, want.size());
  }

  const olivia::Params p8{8, 250};
  OliviaConfig cfg = configFor(p8, 1500);

  // At the sound-card rates, the long text.
  for (double fs : {48000.0, 44100.0, 8000.0}) {
    std::string got = decodeOlivia(modulateOlivia(text, p8, 1500, fs, holdTail(p8)), fs, cfg);
    if (got != text) std::fprintf(stderr, "fs %.0f: got \"%s\"\n", fs, got.c_str());
    CHECK(got == text);
  }

  // The signal while it lasts: found where it is, with full quality.
  {
    DemodStatus st;
    decodeOlivia(modulateOlivia(text, p8, 1500, 12000, 0.0), 12000, cfg, &st);
    CHECK(!st.squelched);
    CHECK(st.quality > 0.9f);
    CHECK_EQ(st.afcOffsetHz, 0.0);
  }

  // Off frequency: found within a quarter of the bandwidth, to half a tone spacing. Not
  // looked for with AFC off, nor outside the range.
  for (double off : {-60.0, -31.25, -20.0, 10.0, 47.0, 62.5}) {
    DemodStatus st;
    auto x = modulateOlivia(brief, p8, 1500 + off, 12000, 0.0);
    std::string got = decodeOlivia(x, 12000, cfg, &st, true);
    if (got != brief) std::fprintf(stderr, "offset %+.1f: got \"%s\"\n", off, got.c_str());
    CHECK(got == brief);
    CHECK(std::fabs(st.afcOffsetHz - off) <= p8.baud() / 4 + 0.01);
  }
  {
    OliviaConfig c = cfg;
    c.afc = false;
    CHECK(decodeOlivia(modulateOlivia(brief, p8, 1500, 12000, 0.0), 12000, c, nullptr, true) == brief);
    CHECK(decodeOlivia(modulateOlivia(brief, p8, 1531.25, 12000, 0.0), 12000, c, nullptr, true).empty());
    CHECK(decodeOlivia(modulateOlivia(brief, p8, 1625, 12000, 0.0), 12000, cfg, nullptr, true).empty());
    c = cfg;
    c.searchHz = 130;
    CHECK(decodeOlivia(modulateOlivia(brief, p8, 1625, 12000, 0.0), 12000, c, nullptr, true) == brief);
  }

  // finish(): the last two blocks are held back until two more have come, or until asked for.
  {
    auto x = modulateOlivia(brief, p8, 1500, 12000, 0.0);
    std::string held = decodeOlivia(x, 12000, cfg);
    CHECK(held.size() < brief.size());
    CHECK(brief.compare(0, held.size(), held) == 0);
    CHECK(decodeOlivia(x, 12000, cfg, nullptr, true) == brief);
  }

  // Noise. SNR is in 3 kHz, as for RTTY and PSK: Olivia 8/250 copies far below what they need.
  for (double snr : {-8.0, -12.0}) {
    int err = 0, extra = 0;
    for (unsigned seed = 1; seed <= 3; ++seed) {
      auto x = modulateOlivia(text, p8, 1500, 12000, holdTail(p8));
      addNoise(x, snr, 12000, seed);
      const std::string got = decodeOlivia(x, 12000, cfg);
      err += errors(text, got);
      extra += static_cast<int>(got.size()) - static_cast<int>(text.size());
    }
    std::printf("Olivia 8/250 SNR %+.0f dB: %d character errors in %zu, %d characters too many\n", snr, err, 3 * text.size(), extra);
    CHECK(err == 0);
    CHECK(extra == 0);
  }
  {
    const olivia::Params p32{32, 1000};
    int err = 0;
    for (unsigned seed = 1; seed <= 2; ++seed) {
      auto x = modulateOlivia(text, p32, 1500, 12000, holdTail(p32));
      addNoise(x, -10.0, 12000, seed);
      err += errors(text, decodeOlivia(x, 12000, configFor(p32, 1500)));
    }
    std::printf("Olivia 32/1000 SNR -10 dB: %d character errors in %zu\n", err, 2 * text.size());
    CHECK(err == 0);
  }
  // Noise alone prints nothing, squelch or no squelch; nor does another mode's signal.
  {
    std::vector<float> noise(12000 * 240, 0.f);
    addNoise(noise, 0.0, 12000, 7);
    DemodStatus st;
    CHECK(decodeOlivia(noise, 12000, cfg, &st, true).empty());
    CHECK(st.squelched);
    CHECK_EQ(st.quality, 0.f);
    CHECK(decodeOlivia(modulateOlivia(text, olivia::Params{4, 250}, 1500, 12000, 0.0), 12000, cfg, nullptr, true).empty());
    CHECK(decodeOlivia(modulateOlivia(text, olivia::Params{16, 500}, 1500, 12000, 0.0), 12000, cfg, nullptr, true).empty());
  }
  // Contestia. The three vectors are what fldigi 4.2.13's encoder gives.
  {
    const uint8_t cq8[32] = {5, 0, 1, 7, 3, 6, 2, 3, 1, 1, 0, 6, 3, 0, 0, 2, 7, 1, 6, 1, 2, 1, 5, 1, 6, 0, 5, 2, 3, 5, 5, 4};
    const uint8_t de32[32] = {20, 0,  8,  19, 31, 22, 3, 28, 24, 20, 16, 8, 5,  30, 17, 24,
                              25, 3,  7,  19, 12, 1,  31, 18, 26, 2,  3,  6, 15, 1,  20, 21};
    const uint8_t k4[32] = {2, 2, 1, 1, 0, 1, 3, 1, 2, 3, 0, 3, 1, 0, 2, 1, 0, 3, 1, 2, 1, 1, 3, 2, 2, 1, 3, 0, 3, 3, 3, 1};
    uint8_t sym[32];
    olivia::encodeBlock(reinterpret_cast<const uint8_t*>("CQ "), 3, sym, true);
    CHECK(std::memcmp(sym, cq8, 32) == 0);
    olivia::encodeBlock(reinterpret_cast<const uint8_t*>("de W1"), 5, sym, true);
    CHECK(std::memcmp(sym, de32, 32) == 0);
    olivia::encodeBlock(reinterpret_cast<const uint8_t*>("k\r"), 2, sym, true);
    CHECK(std::memcmp(sym, k4, 32) == 0);
    // Its character set: capitals for small letters, a question mark for what it lacks.
    for (int c = 32; c < 127; ++c) {
      const int back = olivia::contestiaChar(olivia::contestiaCode(static_cast<uint8_t>(c)));
      const int want = c >= 'a' && c <= 'z' ? c - 32 : c > 'Z' ? '?' : c;
      CHECK_EQ(back, want);
    }
    CHECK_EQ(static_cast<int>(olivia::contestiaChar(olivia::contestiaCode('\r'))), static_cast<int>('\r'));
    CHECK_EQ(static_cast<int>(olivia::contestiaChar(olivia::contestiaCode(8))), 8);

    // In noise, and not read as Olivia nor Olivia as Contestia.
    const olivia::Params c8{8, 250, true};
    const std::string upper = "CQ CQ CQ DE W1AW W1AW W1AW PSE K";
    int err = 0, extra = 0;
    for (unsigned seed = 1; seed <= 3; ++seed) {
      auto x = modulateOlivia(upper, c8, 1500, 12000, holdTail(c8));
      addNoise(x, -8.0, 12000, seed);
      const std::string got = decodeOlivia(x, 12000, configFor(c8, 1500));
      err += errors(upper, got);
      extra += static_cast<int>(got.size()) - static_cast<int>(upper.size());
    }
    std::printf("Contestia 8/250 SNR -8 dB: %d character errors in %zu, %d characters too many\n", err, 3 * upper.size(), extra);
    CHECK(err == 0);
    CHECK(extra <= 3);   // a block of the noise before the signal can pass with it: one block here
    CHECK(decodeOlivia(modulateOlivia(upper, c8, 1500, 12000, 0.0), 12000, cfg, nullptr, true).empty());
    CHECK(decodeOlivia(modulateOlivia(text, p8, 1500, 12000, 0.0), 12000, configFor(c8, 1500), nullptr, true).empty());
  }

  // The lower sideband turns the tones upside down: read with `reverse`, and not without.
  // (A signal sent the right way up and received on the other sideband is the same thing.)
  // Upside down, the Gray code has one bit of every symbol wrong, which is one character
  // of every block: the rest reads, so the text is garbled and not absent.
  for (bool contestia : {false, true}) {
    const olivia::Params p{8, 250, contestia};
    const std::string want = contestia ? "CQ DE W1AW K" : brief;
    OliviaConfig c = configFor(p, 1500);
    auto x = modulateOlivia(brief, p, 1500, 12000, holdTail(p), true, true);
    CHECK(decodeOlivia(x, 12000, c, nullptr, true) != want);
    c.reverse = true;
    CHECK(decodeOlivia(x, 12000, c) == want);
    CHECK(decodeOlivia(modulateOlivia(brief, p, 1500, 12000, holdTail(p)), 12000, c, nullptr, true) != want);
  }

  // How long the text is held back: by two blocks, one or none after the end of a block.
  // Whatever the setting, a transmission is printed from its first block on.
  {
    auto x = modulateOlivia(text, p8, 1500, 12000, 0.0);   // cut off at its last sample
    size_t before = text.size() + 1;
    for (int hold : {0, 1, 2}) {
      OliviaConfig c = cfg;
      c.holdBlocks = hold;
      const std::string got = decodeOlivia(x, 12000, c);
      std::printf("Olivia 8/250 held back by %d block(s): %zu of %zu characters at the end of the signal\n", hold, got.size(), text.size());
      CHECK(text.compare(0, got.size(), got) == 0);
      CHECK(got.size() < before);   // each block of hold is three characters later
      before = got.size();
      CHECK(decodeOlivia(x, 12000, c, nullptr, true) == text);
    }
  }

  // A block cut short (the transmitter keyed, the recording at its end): finish() prints
  // what stands out of it, and nothing of a block that had barely begun.
  {
    const std::string twelve = "ABCDEFGHIJKL";   // four blocks of 8/250
    auto x = modulateOlivia(twelve, p8, 1500, 12000, 0.0, false);
    const size_t block = static_cast<size_t>(p8.blockSeconds() * 12000);
    x.resize(x.size() - block / 4);   // the last quarter of the fourth block is missing
    CHECK(decodeOlivia(x, 12000, cfg, nullptr, true) == twelve);
    x.resize(x.size() - block / 2);   // and now three quarters of it
    CHECK(decodeOlivia(x, 12000, cfg, nullptr, true) == "ABCDEFGHI");
  }

  // The modes with four tones have the weakest block code (two characters a block), and
  // noise used to print a burst of text every few minutes in them. A signal has to stand
  // out for three blocks running before it is taken for one.
  for (bool contestia : {false, true}) {
    const olivia::Params p4{4, 250, contestia};
    std::vector<float> noise(12000 * 1200, 0.f);
    addNoise(noise, 0.0, 12000, contestia ? 23 : 17);
    const std::string got = decodeOlivia(noise, 12000, configFor(p4, 1500), nullptr, true);
    std::printf("%s 4/250, 20 minutes of noise: %zu characters\n", contestia ? "Contestia" : "Olivia", got.size());
    CHECK(got.size() <= (contestia ? 24u : 12u));
  }

  // Tuning by eye: the levels across the band stand on the tones of a signal tuned in,
  // and between them when it is half a tone spacing off.
  {
    auto levels = [&](double offHz) {
      OliviaDemod d(cfg);
      auto x = modulateOlivia(text, p8, 1500 + offHz, 12000, 0.0, false);
      d.process(x.data(), x.size());
      std::vector<float> v;
      d.toneLevels(v);
      return v;
    };
    const int m = OliviaDemod::kToneMargin;
    auto on = levels(0);
    CHECK_EQ(on.size(), static_cast<size_t>(2 * 8 - 1 + 4 * m));
    float tones = 0, between = 0, outside = 0;
    for (size_t i = 0; i < on.size(); ++i) {
      const bool inBand = i >= static_cast<size_t>(2 * m) && i < on.size() - 2 * m;
      if (!inBand) outside = std::max(outside, on[i]);
      else if (i % 2 == 0) tones += on[i] / 8;
      else between = std::max(between, on[i]);
    }
    std::printf("Olivia tone display: tones %.2f, between them %.2f, outside the band %.2f\n", tones, between, outside);
    CHECK(tones > 0.5f);
    CHECK(between < 0.5f * tones);
    CHECK(outside < 0.2f * tones);
    // Noise alone leaves the display nearly empty.
    {
      OliviaDemod d(cfg);
      std::vector<float> noise(12000 * 20, 0.f), v;
      addNoise(noise, 0.0, 12000, 5);
      d.process(noise.data(), noise.size());
      d.toneLevels(v);
      float sum = 0;
      for (float x : v) sum += x / v.size();
      std::printf("Olivia tone display on noise: %.2f on average\n", sum);
      CHECK(sum < 0.25f);
    }
    auto off = levels(p8.baud() / 2);
    float odd = 0, even = 0;
    for (size_t i = 0; i < off.size(); ++i) (i % 2 ? odd : even) += off[i];
    CHECK(odd > even);
  }

  // A click on the waterfall near a signal lands on the middle of its band.
  {
    for (const olivia::Params p : {olivia::Params{8, 250}, olivia::Params{16, 500}, olivia::Params{4, 125, true}}) {
      auto x = modulateOlivia(text + text, p, 1400, 12000, 0.0, false);
      addNoise(x, 10.0, 12000, 3);
      SpectrumAnalyzer sa(4096, 12000, 0.875);
      std::vector<float> db, avg;
      for (size_t pos = 0; pos + 512 <= x.size(); pos += 512)
        if (sa.process(x.data() + pos, 512, db)) {
          if (avg.empty()) avg.assign(db.size(), 0.f);
          for (size_t k = 0; k < db.size(); ++k) avg[k] += 0.1f * (std::pow(10.f, db[k] / 10.f) - avg[k]);
        }
      std::vector<float> sorted = avg;
      std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 4, sorted.end());
      const float noise = sorted[sorted.size() / 4];
      for (double click : {1400.0 - 0.4 * p.bandwidthHz, 1400.0 - 20, 1400.0 + 0.4 * p.bandwidthHz}) {
        const double c = bandCenterNear(avg, sa.binHz(), click, noise, p.bandwidthHz);
        if (std::fabs(c - 1400) > p.baud() / 2) std::fprintf(stderr, "%d/%d click %.0f: %.1f\n", p.tones, p.bandwidthHz, click, c);
        CHECK(std::fabs(c - 1400) <= p.baud() / 2);   // within what the decoder then finds by itself
      }
      CHECK_EQ(bandCenterNear(avg, sa.binHz(), 2600.0, noise, p.bandwidthHz), 2600.0);   // nothing there
    }
  }

  // The squelch all the way up still passes a clean signal.
  {
    OliviaConfig c = cfg;
    c.squelch = 1.0f;
    CHECK(decodeOlivia(modulateOlivia(brief, p8, 1500, 12000, holdTail(p8)), 12000, c) == brief);
  }

  // The modulator as the transmitter drives it: idle before any text, text as typed, a
  // pause, more text, the end.
  {
    const double fs = 48000;
    OliviaModulator mod(fs);
    mod.setParams(p8);
    mod.setCarrier(1200);
    mod.setAmplitude(0.5f);
    mod.setIdleMode(TextModulator::Idle::Keepalive);
    std::vector<float> out, buf(480);
    auto run = [&](double seconds) {
      for (size_t n = 0; n < seconds * fs; n += buf.size()) {
        mod.generate(buf.data(), buf.size());
        out.insert(out.end(), buf.begin(), buf.end());
      }
    };
    auto drain = [&] { while (mod.pending() > 0 || mod.sendingChar()) run(0.01); };
    CHECK(!mod.busy());
    run(1.5);                       // the two tones, then the first empty block begins
    CHECK(mod.busy());
    CHECK(!mod.sendingChar());
    for (unsigned char c : text) CHECK(mod.queueChar(c));
    CHECK(!mod.queueChar(200));     // not ASCII
    CHECK(mod.pending() == text.size());
    drain();
    run(5.0);                       // the operator pauses: empty blocks
    CHECK(mod.busy());
    for (unsigned char c : std::string(" de N0CALL k")) mod.queueChar(c);
    drain();
    mod.setIdleMode(TextModulator::Idle::Silence);
    while (mod.busy()) run(0.01);
    const size_t end = out.size();
    run(0.3);
    // Never above the set level, silent once over, no step at the end.
    float peak = 0, tail = 0, endStep = 0;
    for (size_t i = 0; i < out.size(); ++i) {
      peak = std::max(peak, std::fabs(out[i]));
      if (i >= end) tail = std::max(tail, std::fabs(out[i]));
    }
    for (size_t i = end - 480; i < end; ++i) endStep = std::max(endStep, std::fabs(out[i]));
    CHECK(peak <= 0.5f + 1e-4f && peak > 0.49f);
    CHECK_EQ(tail, 0.f);
    CHECK(endStep < 0.05f);
    // What was echoed is what was queued.
    uint8_t sent[512];
    const size_t n = mod.takeSentChars(sent, sizeof sent);
    CHECK(std::string(reinterpret_cast<const char*>(sent), n) == text + " de N0CALL k");
    // Decodes; the empty blocks print nothing.
    out.insert(out.end(), static_cast<size_t>(fs * holdTail(p8)), 0.f);
    std::string got = decodeOlivia(out, fs, configFor(p8, 1200));
    if (got != text + " de N0CALL k") std::fprintf(stderr, "modulator: got \"%s\"\n", got.c_str());
    CHECK(got == text + " de N0CALL k");
    // It keeps to its band: 250 Hz of tones, next to nothing beyond 250 Hz from the middle.
    SpectrumAnalyzer sa(16384, fs, 0.5);
    std::vector<float> db;
    std::vector<double> sum;
    for (size_t pos = 0; pos + 4096 <= end; pos += 4096) {
      if (!sa.process(out.data() + pos, 4096, db)) continue;
      if (sum.empty()) sum.assign(db.size(), 0.0);
      for (size_t k = 0; k < db.size(); ++k) sum[k] += std::pow(10.0, db[k] / 10.0);
    }
    double in = 0, outside = 0;
    for (size_t k = 0; k < sum.size(); ++k) (std::fabs(k * sa.binHz() - 1200) <= 250 ? in : outside) += sum[k];
    std::printf("Olivia modulator: %.1f dB of the power is beyond 250 Hz from the middle\n", 10 * std::log10(outside / in));
    CHECK(outside < in * 1e-4);

    // Without the two tones the text starts at once, and the transmission is two seconds shorter.
    const size_t withTones = modulateOlivia(brief, p8, 1200, fs, 0.0).size();
    const size_t without = modulateOlivia(brief, p8, 1200, fs, 0.0, false).size();
    CHECK(std::fabs((withTones - without) / fs - 2 * 4 * 0.256) < 0.05);
    CHECK(decodeOlivia(modulateOlivia(brief, p8, 1200, fs, holdTail(p8), false), fs, configFor(p8, 1200)) == brief);

    // Tune: a steady tone in the middle of the band, which ends when told to.
    OliviaModulator tune(fs);
    tune.setParams(p8);
    tune.setCarrier(1200);
    tune.setAmplitude(0.5f);
    tune.setIdleMode(TextModulator::Idle::Carrier);
    std::vector<float> t(static_cast<size_t>(fs));
    tune.generate(t.data(), t.size());
    CHECK(tune.busy());
    float lo = 1;
    int crossings = 0;
    for (size_t i = t.size() / 2; i + 40 < t.size(); i += 40) {
      float m = 0;
      for (size_t j = 0; j < 40; ++j) m = std::max(m, std::fabs(t[i + j]));
      lo = std::min(lo, m);
    }
    for (size_t i = t.size() / 2 + 1; i < t.size(); ++i) crossings += (t[i - 1] < 0) != (t[i] < 0);
    CHECK(lo > 0.49f);
    CHECK(std::abs(crossings - 1200) <= 2);   // 1200 Hz for half a second
    tune.setIdleMode(TextModulator::Idle::Silence);
    tune.generate(t.data(), t.size());
    CHECK(!tune.busy());
    CHECK_EQ(t.back(), 0.f);
    // restart() cuts a transmission off.
    for (unsigned char c : text) mod.queueChar(c);
    run(3.0);
    CHECK(mod.busy());
    mod.clearQueue();
    mod.restart();
    run(0.1);
    CHECK(!mod.busy());
  }

  // The receiver in an Olivia mode prints on its primary slot, takes tones and bandwidth
  // from the mode, and RTTY is back afterwards.
  {
    EventQueue q;
    Receiver rx(nullptr, &q);
    PskConfig c;
    c.carrierHz = 1000;
    rx.configurePsk(c);
    rx.setMode(RxMode::Olivia8_250);
    CHECK_EQ(rx.oliviaConfig().tones, 8);
    CHECK_EQ(rx.oliviaConfig().bandwidthHz, 250);
    CHECK_EQ(rx.oliviaConfig().centerHz, 1000.0);
    std::string got = receiverText(rx, q, modulateOlivia(text, p8, 1000, 48000, holdTail(p8)), 48000);
    if (got != text) std::fprintf(stderr, "receiver: got \"%s\"\n", got.c_str());
    CHECK(got == text);
    CHECK_EQ(rx.audioStatus().chars, text.size());

    // The end of a recording: finish() brings out what is held back.
    auto cut = modulateOlivia(brief, p8, 1000, 48000, 0.0);
    std::string part = receiverText(rx, q, cut, 48000);
    CHECK(part.size() < brief.size());
    rx.finish();
    Event e;
    while (q.pop(e))
      if (auto* t = std::get_if<RxTextEvent>(&e); t && t->slot == rx.primarySlot()) part += t->text;
    CHECK(part == brief);

    // Keying does the same, ahead of what is sent; what is "received" while transmitting is not printed.
    part = receiverText(rx, q, cut, 48000);
    rx.setMuted(true);
    part += receiverText(rx, q, std::vector<float>(4800, 0.f), 48000);
    CHECK(part == brief);
    CHECK(receiverText(rx, q, modulateOlivia(brief, p8, 1000, 48000, holdTail(p8)), 48000).empty());
    rx.setMuted(false);

    // Another mode: its own tones and bandwidth.
    rx.setMode(RxMode::Olivia16_500);
    CHECK_EQ(rx.oliviaConfig().tones, 16);
    CHECK_EQ(rx.oliviaConfig().bandwidthHz, 500);
    const olivia::Params p16{16, 500};
    CHECK(receiverText(rx, q, modulateOlivia(text, p8, 1000, 48000, holdTail(p8)), 48000).empty());
    CHECK(receiverText(rx, q, modulateOlivia(brief, p16, 1000, 48000, holdTail(p16)), 48000) == brief);

    rx.setMode(RxMode::Rtty);
    RttyParams rp;
    std::string rtty = receiverText(rx, q, modulate("RYRYRY THE QUICK BROWN FOX", rp, 48000), 48000);
    CHECK(rtty.find("RYRYRY THE QUICK BROWN") != std::string::npos);
    CHECK(receiverText(rx, q, modulateOlivia(brief, p8, 1000, 48000, holdTail(p8)), 48000).find("W1AW") == std::string::npos);
  }

  // The transmitter in the audio modes, as the sound card drives it: the text typed, the
  // echo, a stop that lets the text run out, and what a receiver in the same mode prints.
  for (ModemMode mode : {ModemMode::Olivia8_250, ModemMode::Olivia16_500, ModemMode::Psk63}) {
    AudioEngine engine;   // no device: the transmitter's audio is pulled here
    EventQueue events;
    Transmitter tx(&engine, nullptr, &events);
    TxConfig tc;
    tc.method = TxConfig::Method::FskUart;   // RTTY's keying method does not apply to these modes
    tc.afskLevel = 0.5f;
    tc.pttLeadMs = 0;
    std::string err;
    // (the FSK device is not opened: a configuration that fails leaves the audio modes usable)
    tx.configure(tc, RttyParams{}, err);
    tx.setMode(mode);
    tx.setPskCarrier(1300);
    CHECK(tx.mode() == mode);
    const std::string msg = "CQ de N0CALL k";
    tx.sendText("CQ de ");
    tx.startTx();
    CHECK(tx.transmitting());
    CHECK(engine.txSource() != nullptr);
    std::vector<float> out, buf(480);
    std::string echo;
    auto pull = [&](int buffers) {
      for (int i = 0; i < buffers && engine.txSource(); ++i) {
        engine.txSource()->generate(buf.data(), buf.size());
        out.insert(out.end(), buf.begin(), buf.end());
      }
      tx.tick();
      Event e;
      while (events.pop(e))
        if (auto* t = std::get_if<TxEchoEvent>(&e)) echo += t->text;
    };
    pull(300);                    // three seconds in: the operator types the rest
    tx.sendText("N0CALL k");
    while (tx.pending() > 0) pull(10);
    tx.stopTx();
    CHECK(tx.stopping() || !tx.transmitting());
    for (int i = 0; i < 400 && tx.transmitting(); ++i) {
      pull(10);
      if (!engine.txSource() || tx.pending() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(!tx.transmitting());
    CHECK(engine.txSource() == nullptr);
    CHECK(echo == msg);
    float peak = 0;
    for (float v : out) peak = std::max(peak, std::fabs(v));
    CHECK(peak <= 0.5f + 1e-4f && peak > 0.45f);
    CHECK(std::fabs(out.back()) < 0.01f);   // ended, not cut off

    EventQueue q;
    Receiver rx(nullptr, &q);
    PskConfig c;
    c.carrierHz = 1300;
    rx.configurePsk(c);
    rx.setMode(mode);
    out.insert(out.end(), 48000 * 6, 0.f);
    std::string got = receiverText(rx, q, out, 48000);
    if (got.find(msg) == std::string::npos) std::fprintf(stderr, "%s transmitter: got \"%s\"\n", modemModeName(mode), got.c_str());
    CHECK(got.find(msg) != std::string::npos);
    if (isOlivia(mode)) CHECK(got == msg);
  }

  // An Olivia QSO in ADIF is MODE OLIVIA with the tones and bandwidth in SUBMODE.
  {
    Qso q;
    q.call = "W1AW";
    q.timeUtc = "2026-12-04 12:34:56";
    q.mode = modemModeName(ModemMode::Olivia8_250);
    CHECK(adifRecord(q, "N0CALL", "", AdifStyle::Wsjtx).find("<mode:6>OLIVIA<submode:12>OLIVIA 8/250") != std::string::npos);
    q.mode = modemModeName(ModemMode::Olivia32_1000);
    CHECK(adifRecord(q, "N0CALL", "", AdifStyle::Fldigi).find("<MODE:6>OLIVIA<SUBMODE:14>OLIVIA 32/1000") != std::string::npos);
    CHECK_EQ(std::string(fldigiModemName(ModemMode::Olivia16_1000)), std::string("OLIVIA-16/1K"));
    // Contestia: ADIF's mode for it, and no submode.
    q.mode = modemModeName(ModemMode::Contestia8_250);
    const std::string rec = adifRecord(q, "N0CALL", "", AdifStyle::Fldigi);
    CHECK(rec.find("<MODE:8>CONTESTI") != std::string::npos);
    CHECK(rec.find("SUBMODE") == std::string::npos);
  }

  TEST_MAIN_END();
}
