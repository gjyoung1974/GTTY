// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The tuning scope's mark and space circuits: a tone on the mark frequency swings X the
// full way and Y a part of it (the ellipse is open, and lies along X); the space tone
// does the same the other way round; a tone off frequency swings its own axis less.
#include <cmath>
#include <vector>

#include "core/dsp/scope_tube.h"
#include "check.h"

using namespace gtty;

namespace {
struct Swing { float x = 0, y = 0; };

Swing swingOf(double toneHz) {
  ScopeTube tube;
  tube.configure(12000, 2125, 2295, 45.45);
  std::vector<float> audio(12000);
  for (size_t i = 0; i < audio.size(); ++i) audio[i] = 0.2f * static_cast<float>(std::sin(2.0 * M_PI * toneHz * i / 12000.0));
  std::vector<ScopePoint> pts;
  tube.process(audio.data(), 6000);   // the circuits ring up
  tube.take(pts);
  pts.clear();
  tube.process(audio.data() + 6000, 3000);
  tube.take(pts);
  Swing s;
  for (const auto& p : pts) { s.x = std::max(s.x, std::fabs(p.x)); s.y = std::max(s.y, std::fabs(p.y)); }
  return s;
}
}  // namespace

int main() {
  const Swing mark = swingOf(2125), space = swingOf(2295), off = swingOf(2165);
  CHECK(mark.x > 0.95f && mark.x < 1.05f);     // whatever the level of the audio
  CHECK(mark.y > 0.15f && mark.y < 0.40f);     // open, not a line, and clearly along X
  CHECK(space.y > 0.95f && space.y < 1.05f);
  CHECK(space.x > 0.15f && space.x < 0.40f);
  CHECK(off.y > mark.y * 1.2f);                // 40 Hz off: more of it in the other circuit

  ScopeTube tube;                              // four points for a sample, and no more kept than is drawn
  tube.configure(12000, 2125, 2295, 45.45);
  std::vector<float> audio(100, 0.1f);
  std::vector<ScopePoint> pts;
  tube.process(audio.data(), audio.size());
  tube.take(pts);
  CHECK_EQ(pts.size(), size_t{400});
  TEST_MAIN_END();
}
