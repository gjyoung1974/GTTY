// The sample-rate converter, the waterfall's spectrum, and reading and writing sound files.
#include <unistd.h>

#include <algorithm>

#include <cmath>
#include <filesystem>
#include <numeric>
#include <string>
#include <vector>

#include "core/audio/wav_file.h"
#include "core/dsp/resampler.h"
#include "core/dsp/spectrum.h"
#include "check.h"

using namespace gtty;

namespace {

std::vector<float> tone(double hz, double fs, double seconds, float amp = 1.f) {
  std::vector<float> x(static_cast<size_t>(fs * seconds));
  for (size_t i = 0; i < x.size(); ++i) x[i] = amp * static_cast<float>(std::sin(2 * M_PI * hz * static_cast<double>(i) / fs));
  return x;
}

double rms(const std::vector<float>& x, size_t from, size_t to) {
  double s = 0;
  for (size_t i = from; i < to; ++i) s += static_cast<double>(x[i]) * x[i];
  return std::sqrt(s / static_cast<double>(to - from));
}

double zeroCrossHz(const std::vector<float>& x, size_t from, size_t to, double fs) {
  int n = 0;
  for (size_t i = from + 1; i < to; ++i) if ((x[i - 1] < 0) != (x[i] < 0)) ++n;
  return n * fs / (2.0 * static_cast<double>(to - from));
}

size_t peakBin(const std::vector<float>& db) {
  return static_cast<size_t>(std::max_element(db.begin(), db.end()) - db.begin());
}

}  // namespace

int main() {
  // ----------------------------------------------- resampler
  for (double inRate : {48000.0, 44100.0, 8000.0, 96000.0}) {
    const double outRate = 12000.0;
    Resampler rs(inRate, outRate);
    CHECK(!rs.identity());
    CHECK(std::fabs(rs.ratio() - outRate / inRate) < 1e-12);
    auto x = tone(1000, inRate, 2.0, 0.5f);
    // In pieces of uneven size, as the sound card delivers: the result is one stream.
    std::vector<float> y;
    size_t at = 0, piece = 37;
    while (at < x.size()) {
      size_t n = std::min(piece, x.size() - at);
      rs.process(x.data() + at, n, y);
      at += n;
      piece = piece * 7 % 1021 + 1;
    }
    // As many samples as the ratio says (the converter keeps a short tail back).
    CHECK(std::fabs(static_cast<double>(y.size()) - 2.0 * outRate) < 0.02 * outRate);
    // The same tone at the same level, without clicks where the pieces join.
    size_t a = y.size() / 4, b = y.size() * 3 / 4;
    CHECK(std::fabs(zeroCrossHz(y, a, b, outRate) - 1000) < 2.0);
    CHECK(std::fabs(rms(y, a, b) - 0.5 / std::sqrt(2.0)) < 0.01);
    float peak = 0;
    for (size_t i = a; i < b; ++i) peak = std::max(peak, std::fabs(y[i]));
    CHECK(peak < 0.52f);

    // What is above half the output rate does not fold down into the passband.
    if (inRate > 2 * 9000.0) {
      rs.reset();
      auto hi = tone(9000, inRate, 1.0, 0.5f);
      std::vector<float> z;
      rs.process(hi.data(), hi.size(), z);
      CHECK(z.size() > 6000);
      if (z.size() > 6000) CHECK(rms(z, z.size() / 4, z.size() * 3 / 4) < 0.01);
    }
  }
  {
    Resampler same(12000, 12000);
    CHECK(same.identity());
    auto x = tone(700, 12000, 0.1);
    std::vector<float> y;
    same.process(x.data(), x.size(), y);
    CHECK(y == x);
    same.process(x.data(), 0, y);          // nothing in, nothing more out
    CHECK_EQ(y.size(), x.size());
    // Appends: what was in `out` stays.
    Resampler up(8000, 12000);
    std::vector<float> out(5, 9.f);
    auto u = tone(500, 8000, 0.5);
    up.process(u.data(), u.size(), out);
    CHECK(out.size() > 5 + 5000);
    CHECK_EQ(out[0], 9.f);
    CHECK_EQ(out[4], 9.f);
  }

  // ----------------------------------------------- spectrum
  {
    const double fs = 12000;
    SpectrumAnalyzer sa(2048, fs);
    CHECK_EQ(sa.bins(), size_t{1025});
    CHECK(std::fabs(sa.binHz() - fs / 2048) < 1e-9);
    std::vector<float> db;
    // Fewer samples than one transform: no frame yet.
    auto x = tone(1500, fs, 2.0, 0.5f);
    CHECK(!sa.process(x.data(), 1000, db));
    // Then one every half transform (the overlap), however the samples arrive.
    int frames = 0;
    size_t at = 1000;
    std::vector<float> last;
    while (at < x.size()) {
      size_t n = std::min<size_t>(300, x.size() - at);
      if (sa.process(x.data() + at, n, db)) { ++frames; last = db; }
      at += n;
    }
    const int expect = static_cast<int>((x.size() - 2048) / 1024) + 1;
    CHECK(std::abs(frames - expect) <= 1);
    CHECK_EQ(last.size(), sa.bins());
    // The tone is where it should be and far above everything away from it.
    const size_t want = static_cast<size_t>(std::lround(1500 / sa.binHz()));
    CHECK(last.size() == sa.bins() && std::abs(static_cast<long>(peakBin(last)) - static_cast<long>(want)) <= 1);
    if (last.size() == sa.bins()) {
      float away = -1e9f;
      for (size_t i = 0; i < last.size(); ++i)
        if (i + 12 < want || i > want + 12) away = std::max(away, last[i]);
      CHECK(last[want] - away > 50);
      // Level: 6 dB less signal reads 6 dB lower.
      SpectrumAnalyzer sb(2048, fs);
      auto half = tone(1500, fs, 1.0, 0.25f);
      std::vector<float> db2, last2;
      for (size_t i = 0; i + 512 <= half.size(); i += 512)
        if (sb.process(half.data() + i, 512, db2)) last2 = db2;
      CHECK(last2.size() == sb.bins() && std::fabs((last[want] - last2[want]) - 6.02f) < 0.5f);
    }
    // Two tones 170 Hz apart are two peaks.
    SpectrumAnalyzer sc(2048, fs);
    auto m = tone(2125, fs, 1.0, 0.5f), s = tone(2295, fs, 1.0, 0.5f);
    for (size_t i = 0; i < m.size(); ++i) m[i] += s[i];
    std::vector<float> d, l;
    for (size_t i = 0; i + 1024 <= m.size(); i += 1024)
      if (sc.process(m.data() + i, 1024, d)) l = d;
    if (l.size() == sc.bins()) {
      size_t bm = static_cast<size_t>(std::lround(2125 / sc.binHz())), bs = static_cast<size_t>(std::lround(2295 / sc.binHz()));
      CHECK(l[bm] - l[(bm + bs) / 2] > 30);
      CHECK(l[bs] - l[(bm + bs) / 2] > 30);
      CHECK(std::fabs(l[bm] - l[bs]) < 3);
    } else {
      CHECK(false);
    }
    // Silence is a finite (very low) level, not minus infinity or NaN.
    SpectrumAnalyzer sz(1024, fs);
    std::vector<float> zero(4096, 0.f), dz;
    bool got = sz.process(zero.data(), zero.size(), dz);
    CHECK(got);
    for (float v : dz) CHECK(std::isfinite(v));
  }

  // ----------------------------------------------- sound files
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("gtty-test-wav-" + std::to_string(getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  {
    std::string err;
    const std::string path = (dir / "tone.wav").string();
    auto x = tone(1000, 12000, 0.5, 0.5f);
    CHECK(writeWavFile(path, x, 12000, err));
    std::vector<float> y;
    double rate = 0;
    CHECK(readAudioFile(path, y, rate, err));
    CHECK_EQ(rate, 12000.0);
    CHECK_EQ(y.size(), x.size());
    double worst = 0;
    for (size_t i = 0; i < std::min(x.size(), y.size()); ++i) worst = std::max(worst, static_cast<double>(std::fabs(x[i] - y[i])));
    CHECK(worst < 1.0 / 16384);            // 16 bits
    // Too loud is clipped, not wrapped round.
    std::vector<float> loud = {0.f, 2.f, -2.f, 0.5f};
    const std::string lp = (dir / "loud.wav").string();
    CHECK(writeWavFile(lp, loud, 8000, err));
    CHECK(readAudioFile(lp, y, rate, err));
    CHECK_EQ(rate, 8000.0);
    CHECK(y.size() == 4 && y[1] > 0.99f && y[2] < -0.99f && std::fabs(y[3] - 0.5f) < 0.001f);
    // An empty file is a file with nothing in it.
    const std::string ep = (dir / "empty.wav").string();
    CHECK(writeWavFile(ep, {}, 12000, err));
    CHECK(readAudioFile(ep, y, rate, err));
    CHECK(y.empty());
    // A mono file is not I/Q.
    std::vector<float> i, q;
    err.clear();
    CHECK(!readIqFile(path, i, q, rate, err));
    CHECK(!err.empty());
    // What is not there, and what is not sound.
    err.clear();
    CHECK(!readAudioFile((dir / "missing.wav").string(), y, rate, err));
    CHECK(!err.empty());
    const std::string junk = (dir / "junk.wav").string();
    { FILE* f = fopen(junk.c_str(), "w"); fputs("this is not a sound file\n", f); fclose(f); }
    err.clear();
    CHECK(!readAudioFile(junk, y, rate, err));
    CHECK(!err.empty());
    CHECK(!writeWavFile((dir / "no-such-dir" / "x.wav").string(), x, 12000, err));
  }
  fs::remove_all(dir);
  TEST_MAIN_END();
}
