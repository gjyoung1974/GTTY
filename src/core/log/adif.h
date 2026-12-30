// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// One logged QSO as an ADIF record, for the programs gtty reports QSOs to.
#pragma once
#include <string>

#include "core/log/logbook.h"
#include "core/modem/modem_mode.h"

namespace gtty {

enum class AdifStyle {
  Wsjtx,   // lower-case field names, <EOR>: the WSJT-X "Logged ADIF" UDP message
  Fldigi,  // upper-case field names, <eor>: what fldigi hands to fllog in log.add_record
};

// ADIF's mode and submode for a mode as the logbook stores it: "PSK31" is MODE PSK,
// SUBMODE PSK31; "RTTY" is itself and has no submode. A mode gtty has no modem for (from
// an older log, or a logger) stands as it is.
inline void adifMode(const std::string& mode, std::string& adif, std::string& submode) {
  for (const auto& i : kModemTable)
    if (mode == i.name) { adif = i.adifMode; submode = i.adifSubmode; return; }
  adif = mode;
  submode.clear();
}

// The fields of `q` followed by the end-of-record tag; no header. Empty fields are left out.
std::string adifRecord(const Qso& q, const std::string& myCall, const std::string& myGrid, AdifStyle style);

}  // namespace gtty
