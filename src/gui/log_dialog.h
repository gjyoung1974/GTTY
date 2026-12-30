// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#pragma once
#include <adwaita.h>

#include <functional>
#include <string>

#include "core/log/logbook.h"

namespace gtty {

// Shows (or raises) the non-modal logbook viewer and editor window.
// `onChanged` runs after a QSO is updated or deleted.
// `onSwitchLogbook` runs when the user selects or creates another SQLite logbook file.
GtkWidget* showLogDialog(GtkWidget* parent, Logbook& log, const std::string& dbPath,
                         std::function<void()> onChanged,
                         std::function<void(const std::string&)> onSwitchLogbook);

// Reloads the QSO list of an open logbook window (`win` may be null: there is none).
// `dbPath` is the logbook now open, if it may be another than before. A QSO the operator
// is typing over stays as typed, unless the logbook is another.
void refreshLogDialog(GtkWidget* win, const std::string& dbPath = "");

}  // namespace gtty
