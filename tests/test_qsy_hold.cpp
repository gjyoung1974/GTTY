// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Async QSY dial hold: keeps the requested frequency across stale polls until the rig
// reports it or the timeout expires, and reverts to the previous frequency on failure.
#include <chrono>

#include "check.h"
#include "core/rig/rig_control.h"

using namespace gtty;
using std::chrono::milliseconds;

int main() {
  const QsyHold::Clock::time_point t0{};
  const auto timeout = QsyHold::kTimeout;

  // Stale polls are overridden while in flight and until a poll reports the target.
  {
    QsyHold h;
    h.request(14080010.0, 14080000.0);
    CHECK(h.active());
    CHECK_EQ(*h.polled(true, 14080000.0, t0), 14080010.0);

    // Worker finishes setFreq(14080010) successfully; stale poll still arrives.
    CHECK(!h.finished(14080010.0, true, t0 + milliseconds(100)).has_value());
    CHECK_EQ(*h.polled(true, 14080000.0, t0 + milliseconds(200)), 14080010.0);

    // Poll catches up within 1 Hz -> hold clears.
    CHECK(!h.polled(true, 14080010.2, t0 + milliseconds(300)).has_value());
    CHECK(!h.active());
  }

  // Timeout releases the hold if the rig rounded or never reported the exact target.
  {
    QsyHold h;
    h.request(14080005.0, 14080000.0);
    CHECK(!h.finished(14080005.0, true, t0).has_value());
    CHECK_EQ(*h.polled(true, 14080000.0, t0 + timeout - milliseconds(1)), 14080005.0);
    CHECK(!h.polled(true, 14080000.0, t0 + timeout).has_value());
    CHECK(!h.active());
  }

  // Failed QSY reverts to the previous frequency.
  {
    QsyHold h;
    h.request(14080010.0, 14080000.0);
    auto rev = h.finished(14080010.0, false, t0 + milliseconds(50));
    CHECK(rev.has_value());
    CHECK_EQ(*rev, 14080000.0);
    CHECK(!h.active());
  }

  // Rapid wheel steps: first succeeds, second fails -> reverts to the first (actual rig freq).
  {
    QsyHold h;
    h.request(14080010.0, 14080000.0);
    h.request(14080020.0, 14080010.0);
    // First finished(ok): superseded by 14080020, does not clear hold.
    CHECK(!h.finished(14080010.0, true, t0 + milliseconds(50)).has_value());
    CHECK(h.active());
    // Second finished(fail): reverts to 14080010.
    auto rev = h.finished(14080020.0, false, t0 + milliseconds(100));
    CHECK(rev.has_value());
    CHECK_EQ(*rev, 14080010.0);
    CHECK(!h.active());
  }

  // Disconnect clears the hold.
  {
    QsyHold h;
    h.request(14080010.0, 14080000.0);
    CHECK(!h.polled(false, 0.0, t0 + milliseconds(50)).has_value());
    CHECK(!h.active());
  }

  TEST_MAIN_END();
}
