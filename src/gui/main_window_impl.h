// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Shared by the main_window*.cpp files, which together are the MainWindow class:
//   main_window.cpp              construction, the tick, settings and profiles, receive text
//   main_window_ui.cpp           building the widgets, actions, shortcuts, CSS
//   main_window_tx.cpp           transmit, macros, Tune, CW ID, the rig filter controls
//   main_window_log.cpp          the log row, picking words from the panes, callbook, ADIF export
//   main_window_sidebar.cpp      Skimmer list, band map and cluster, spot feed, PSK Reporter
//   main_window_rpc.cpp          the fldigi XML-RPC server and what its methods act on
//   main_window_gridtracker.cpp  WSJT-X UDP (GridTracker), fllog and Xlog forwarding
//   main_window_upload.cpp       uploads to LoTW (TQSL), QRZ.com, Wavelog and World Radio League
#pragma once
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <future>
#include <stdexcept>

#include "core/log/adif.h"
#include "core/log/cabrillo.h"
#include "core/log/contest.h"
#include "core/log/scoring.h"
#include "core/log/grid.h"
#include "core/version.h"
#include "main_window.h"
#include "prefs_dialog.h"
#include "secret_store.h"
#include "text_append.h"

namespace gtty {

inline const char* const kFilterNames[] = {"Rig", "250", "300", "400", "500", "600", "800", "1000", "1500", "2000", "2400", "3000", nullptr};
inline const int kFilterHz[] = {0, 250, 300, 400, 500, 600, 800, 1000, 1500, 2000, 2400, 3000, 0};
inline const char* const kBauds[] = {"45.45", "50", "75", "100", nullptr};
inline const double kBaudValues[] = {45.45, 50, 75, 100};
inline const char* const kShifts[] = {"170", "200", "425", "450", "850", nullptr};
inline const double kShiftValues[] = {170, 200, 425, 450, 850};
inline const char* const kManualUrl = "https://github.com/gjyoung1974/GTTY/wiki";

// The Mode control lists the modes in the order of kModemTable.
inline guint modemIndex(RxMode m) {
  for (size_t i = 0; i < kModemCount; ++i)
    if (kModemTable[i].mode == m) return static_cast<guint>(i);
  return 0;
}

inline int indexOf(const double* vals, int n, double v) {
  for (int i = 0; i < n; ++i) if (std::fabs(vals[i] - v) < 0.01) return i;
  return 0;
}

inline std::string upper(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace gtty
