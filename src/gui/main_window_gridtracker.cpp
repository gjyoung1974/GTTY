// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// MainWindow: WSJT-X UDP (GridTracker2), fllog and Xlog forwarding.
#include <cstdio>
#include "main_window_impl.h"

namespace gtty {

// ------------------------------------------------------- GridTracker2 / UDP

void MainWindow::openGridTracker() {
  gt_.close();
  gtLastStatusKey_.clear();
  if (!settings_.gtEnabled) return;
  std::string err;
  if (!gt_.open(settings_.gtHost, static_cast<uint16_t>(settings_.gtPort), "gtty", err)) {
    toast("GridTracker: " + err);
    return;
  }
  gt_.onIncoming = [this](const wsjtx::Incoming& in) { gtHandle(in); };
  gt_.send(wsjtx::encodeHeartbeat(gt_.id(), gtty::version()));
  gtLastHeartbeat_ = g_get_monotonic_time();
  gtSendStatus();
}

void MainWindow::gtTick() {
  if (!gt_.isOpen()) return;
  gt_.poll();
  int64_t now = g_get_monotonic_time();
  if (now - gtLastHeartbeat_ > 15 * G_USEC_PER_SEC) {
    gt_.send(wsjtx::encodeHeartbeat(gt_.id(), gtty::version()));
    gtLastHeartbeat_ = now;
  }
  gtSendStatus();
}

void MainWindow::gtSendStatus() {
  if (!gt_.isOpen()) return;
  WsjtxStatus st;
  st.dialFreqHz = static_cast<uint64_t>(std::llround(dialFreqHz()));
  st.mode = modeName();
  st.txMode = modeName();
  st.dxCall = upper(gtk_editable_get_text(GTK_EDITABLE(callEntry_)));
  st.report = gtk_editable_get_text(GTK_EDITABLE(rstSEntry_));
  st.transmitting = tx_.transmitting();
  st.txEnabled = st.transmitting;
  st.decoding = !st.transmitting;
  st.rxDf = static_cast<uint32_t>(std::lround(tunedAudioHz()));
  st.txDf = st.rxDf;
  st.deCall = settings_.myCall;
  st.deGrid = settings_.myGrid;
  std::string key = st.mode + "|" + std::to_string(st.dialFreqHz) + "|" + st.dxCall + "|" + (st.transmitting ? "T" : "R") + "|" + std::to_string(st.rxDf / 10);
  int64_t now = g_get_monotonic_time();
  if (key == gtLastStatusKey_ && now - gtLastStatus_ < 15 * G_USEC_PER_SEC) return;
  gtLastStatusKey_ = key;
  gtLastStatus_ = now;
  gt_.send(wsjtx::encodeStatus(gt_.id(), st));
}

void MainWindow::gtReportLine(const std::string& line) {
  if (!gt_.isOpen() || !settings_.gtSendDecodes || line.empty()) return;
  std::string grid = findGrid(line);
  int64_t nowUnix = static_cast<int64_t>(g_get_real_time() / G_USEC_PER_SEC);
  std::string my = upper(settings_.myCall);
  bool toMe = !my.empty() && upper(line).find(my) != std::string::npos;
  for (const auto& span : findCallsigns(line)) {
    std::string call = upper(line.substr(span.first, span.second));
    if (call == my) continue;
    auto it = gtLastReported_.find(call);
    if (it != gtLastReported_.end() && nowUnix - it->second < 60) continue;  // once a minute per call
    gtLastReported_[call] = nowUnix;
    WsjtxDecode d;
    d.timeMsSinceMidnightUtc = wsjtx::msSinceMidnightUtc(nowUnix);
    float q = 0;
    if (audioMode()) q = quality_;
    else if (rx_.bank().size() > 0) q = rx_.bank().slot(0).demod->status().quality;
    d.snr = static_cast<int32_t>(std::lround(q * 30.0f - 15.0f));
    d.deltaFreq = static_cast<uint32_t>(std::lround(tunedAudioHz()));
    d.mode = modeName();
    // Shape it like a WSJT-X message so GridTracker's parser finds the call and grid.
    d.message = (toMe ? my : std::string("CQ")) + " " + call + (grid.empty() ? "" : " " + grid);
    gt_.send(wsjtx::encodeDecode(gt_.id(), d));
  }
  if (gtLastReported_.size() > 5000) gtLastReported_.clear();
}

void MainWindow::gtReportQso(const Qso& q) {
  if (!gt_.isOpen() || !settings_.gtSendLogged) return;
  WsjtxQso w;
  // The time the log gave the contact, not the time now: the clock may have moved on a
  // second since, and the ADIF record of the same contact carries the logged time. A
  // program that takes both (QLog, WaveLogGate) must find them alike.
  int64_t now = static_cast<int64_t>(g_get_real_time() / G_USEC_PER_SEC);
  int y, mo, d, h, mi, sec;
  if (std::sscanf(q.timeUtc.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &sec) == 6) {
    if (GDateTime* t = g_date_time_new_utc(y, mo, d, h, mi, sec)) {
      now = g_date_time_to_unix(t);
      g_date_time_unref(t);
    }
  }
  w.timeOffUnix = now;
  w.timeOnUnix = now;
  w.dxCall = q.call;
  w.dxGrid = q.grid;
  w.txFreqHz = static_cast<uint64_t>(std::llround(q.freqHz));
  w.mode = q.mode;
  w.reportSent = q.rstSent;
  w.reportRcvd = q.rstRcvd;
  w.name = q.name;
  w.comments = q.comment;
  w.operatorCall = settings_.myCall;
  w.myCall = settings_.myCall;
  w.myGrid = settings_.myGrid;
  w.exchSent = q.exchSent;
  w.exchRcvd = q.exchRcvd;
  gt_.send(wsjtx::encodeQsoLogged(gt_.id(), w));
  // Also the ADIF form, which newer GridTracker builds prefer for log forwarding.
  // Laid out as WSJT-X sends it. The leading newline matters: ADIF text that starts with
  // '<' has no header, and a reader such as QLog's then takes the header tags for QSO fields.
  std::string adif = "\n<adif_ver:5>3.1.4\n<programid:4>gtty\n<EOH>\n" +
                     adifRecord(q, settings_.myCall, settings_.myGrid, AdifStyle::Wsjtx);
  gt_.send(wsjtx::encodeLoggedAdif(gt_.id(), adif));
}

// The same QSO to a logbook server, as fldigi sends it to fllog.
void MainWindow::fllogReportQso(const Qso& q) {
  if (!settings_.fllogEnabled) return;
  fllog_.onResult = [this](bool ok, const std::string& call, const std::string& err) {
    if (!ok) events_.push(MessageEvent{"Logbook server: " + call + " not sent (" + err + ")", true});
  };
  fllog_.setTarget(settings_.fllogHost, static_cast<uint16_t>(settings_.fllogPort));
  fllog_.add(q.call, adifRecord(q, settings_.myCall, settings_.myGrid, AdifStyle::Fldigi));
}

// The same QSO to Xlog, as fldigi and gMFSK hand it over.
void MainWindow::xlogReportQso(const Qso& q) {
  if (!settings_.xlogEnabled) return;
  xlog_.onResult = [this](bool ok, const std::string& call, const std::string& err) {
    if (!ok) events_.push(MessageEvent{"Xlog: " + call + " not sent (" + err + ")", true});
  };
  xlog_.setTarget(settings_.xlogHost, static_cast<uint16_t>(settings_.xlogPort));
  xlog_.add(q.call, xlogRemoteRecord(q, std::string("gtty v ") + gtty::version()));
}

// ------------------------------------------------- N1MM Logger+ UDP broadcasts

N1mmStation MainWindow::n1mmStation() const {
  N1mmStation st;
  st.myCall = settings_.myCall;
  st.stationName = g_get_host_name();
  st.contest = settings_.contestId;
  st.sentExchange = settings_.contestId.empty() ? std::string() : settings_.contestExchange;
  gchar* base = g_path_get_basename(settings_.logDbPath.c_str());
  st.database = base;
  g_free(base);
  return st;
}

void MainWindow::openN1mm() {
  const std::string at = settings_.n1mmEnabled ? settings_.n1mmHost + ":" + std::to_string(settings_.n1mmPort) : "";
  if (at != n1mmOpenAt_) {
    n1mm_.close();
    n1mmOpenAt_.clear();
    n1mmLastRadio_.clear();
    n1mmLastApp_.clear();
    if (at.empty()) return;
    std::string err;
    if (!n1mm_.open(settings_.n1mmHost, static_cast<uint16_t>(settings_.n1mmPort), err)) {
      toast("N1MM broadcasts: " + err);
      return;
    }
    n1mmOpenAt_ = at;
  }
  if (!n1mm_.isOpen()) return;
  // Who is sending, and in which contest: at the start and whenever either changes.
  const std::string app = n1mm::appInfo(n1mmStation());
  if (app != n1mmLastApp_) {
    n1mm_.send(app);
    n1mmLastApp_ = app;
  }
  n1mmTick();
}

void MainWindow::n1mmTick() {
  if (!n1mm_.isOpen() || !settings_.n1mmSendRadio) return;
  N1mmRadio r;
  r.rxHz = dialFreqHz();
  r.mode = modeName();
  r.transmitting = tx_.transmitting();
  r.connected = rigState_.connected;
  r.running = autoCq_;
  const std::string doc = n1mm::radioInfo(r, n1mmStation());
  const int64_t now = g_get_monotonic_time();
  if (doc == n1mmLastRadio_ && now - n1mmLastRadioAt_ < 10 * G_USEC_PER_SEC) return;
  n1mmLastRadio_ = doc;
  n1mmLastRadioAt_ = now;
  n1mm_.send(doc);
}

void MainWindow::n1mmReportQso(const Qso& q, int serial) {
  if (!n1mm_.isOpen() || !settings_.n1mmSendContacts) return;
  // What the country file knows of the station, and what the QSO scored.
  N1mmScore sc;
  CountryInfo where = cty_.lookup(q.call);
  for (size_t i = 0; i < scoreIds_.size() && i < score_.perQso.size(); ++i) {
    if (scoreIds_[i] != q.id) continue;
    const QsoScore& r = score_.perQso[i];
    if (r.country.found) where = r.country;      // by the list the contest goes by
    sc.points = r.points;
    for (int m = 0; m < 3; ++m) sc.mult[m] = r.mult[m];
  }
  if (where.found) {
    sc.countryPrefix = where.prefix;
    sc.continent = where.continent;
    sc.zone = where.cqZone;
  }
  if (!n1mm_.send(n1mm::contactInfo(q, n1mmStation(), serial, sc)))
    toast("N1MM broadcasts: " + q.call + " not sent");
}

void MainWindow::gtHandle(const wsjtx::Incoming& in) {
  using T = wsjtx::Incoming::Type;
  switch (in.type) {
    case T::Reply: {
      if (!settings_.gtAcceptReply) return;
      // Message is "CQ CALL GRID" / "MYCALL CALL GRID" style: pick the first callsign that is not ours.
      std::string my = upper(settings_.myCall);
      std::string picked, grid = findGrid(in.reply.message);
      for (const auto& span : findCallsigns(in.reply.message)) {
        std::string c = upper(in.reply.message.substr(span.first, span.second));
        if (c != my) { picked = c; break; }
      }
      if (picked.empty()) return;
      gtk_editable_set_text(GTK_EDITABLE(callEntry_), picked.c_str());
      ctx_.call = picked;
      ctx_.grid = grid;
      toast("GridTracker: " + picked + (grid.empty() ? "" : " (" + grid + ")"));
      break;
    }
    case T::HaltTx:
      if (!in.autoTxOnly) abortTx();
      break;
    case T::FreeText:
      if (!in.text.empty()) insertTxText(in.text);
      if (in.send) startTx();
      break;
    case T::Clear:
    case T::Close:
    case T::Unknown:
      break;
  }
}

}  // namespace gtty
