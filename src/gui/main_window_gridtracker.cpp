// MainWindow: WSJT-X UDP (GridTracker2), fllog and Xlog forwarding.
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
  int64_t now = static_cast<int64_t>(g_get_real_time() / G_USEC_PER_SEC);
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
