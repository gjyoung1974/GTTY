// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Thread-safe event queue from the DSP / rig / keyer threads to the UI.
#pragma once
#include <mutex>
#include <queue>
#include <string>
#include <variant>
#include <vector>

#include "core/log/callbook.h"
#include "core/log/log_upload.h"
#include "core/modem/rtty_demodulator.h"
#include "core/net/cluster_client.h"
#include "core/rig/rig_control.h"

namespace gtty {

struct RxTextEvent { int slot; std::string text; };
struct TxEchoEvent { std::string text; };
struct SpectrumEvent { std::vector<float> db; double binHz; };
struct ScopeEvent { int slot; std::vector<ScopePoint> points; };
// afcEpoch: Receiver::afcEpoch() when the status was taken. One from before the last AFC
// reset still says where AFC was then.
struct DemodStatusEvent { int slot; DemodStatus status; unsigned afcEpoch = 0; };
struct LevelEvent { float rxPeak; size_t overruns; };
struct RigStateEvent { RigState state; };
struct QsyResultEvent { double hz; bool ok; std::string error; };
struct PttEvent { bool on; };
struct MessageEvent { std::string text; bool error; };
struct ClusterSpotEvent { Spot spot; };
struct ClusterStatusEvent { bool connected; std::string info; };
struct ClusterLineEvent { std::string line; };
struct CallbookEvent { CallbookResult result; };
// Text decoded by one skimmer channel: at this audio mark frequency in RTTY, at this carrier in PSK.
struct SkimmerTextEvent { double markHz; float quality; std::string text; };
// Olivia: the level at every half tone spacing across the band and `margin` tone spacings
// either side (OliviaDemod::toneLevels), for the tuning display.
struct ToneEvent { std::vector<float> levels; int margin; };
// One answer of an online logbook (log_upload.h) for the QSOs with these ids, and the
// uploader's queue having run empty.
struct LogUploadEvent { UploadService service; std::vector<int64_t> ids; UploadResult result; };
struct LogUploadIdleEvent {};

using Event = std::variant<RxTextEvent, TxEchoEvent, SpectrumEvent, ScopeEvent, DemodStatusEvent,
                           LevelEvent, RigStateEvent, QsyResultEvent, PttEvent, MessageEvent, ClusterSpotEvent,
                           ClusterStatusEvent, ClusterLineEvent, CallbookEvent, SkimmerTextEvent, ToneEvent,
                           LogUploadEvent, LogUploadIdleEvent>;

class EventQueue {
 public:
  void push(Event e) {
    std::lock_guard<std::mutex> lk(mu_);
    if (q_.size() > 10000) q_.pop();
    q_.push(std::move(e));
  }
  bool pop(Event& e) {
    std::lock_guard<std::mutex> lk(mu_);
    if (q_.empty()) return false;
    e = std::move(q_.front());
    q_.pop();
    return true;
  }
  size_t size() const { std::lock_guard<std::mutex> lk(mu_); return q_.size(); }

 private:
  mutable std::mutex mu_;
  std::queue<Event> q_;
};

}  // namespace gtty
