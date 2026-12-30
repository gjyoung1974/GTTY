// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// MainWindow: the Skimmer list, the band map and cluster, the spot feed, PSK Reporter.
#include "main_window_impl.h"

namespace gtty {

// ------------------------------------------------------------ station aids

GtkWidget* MainWindow::buildBandMap() {
  bandMapBox_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_size_request(bandMapBox_, 260, -1);
  gtk_widget_set_margin_bottom(bandMapBox_, 4);
  GtkWidget* head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  sideStack_ = gtk_stack_new();
  GtkWidget* switcher = gtk_stack_switcher_new();
  gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(sideStack_));
  gtk_widget_set_hexpand(switcher, TRUE);
  gtk_box_append(GTK_BOX(head), switcher);
  bandMapThisBandCheck_ = gtk_check_button_new_with_label("This band");
  gtk_check_button_set_active(GTK_CHECK_BUTTON(bandMapThisBandCheck_), settings_.bandMapThisBand);
  g_signal_connect(bandMapThisBandCheck_, "toggled", G_CALLBACK(+[](GtkCheckButton* b, gpointer p) {
    auto* self = static_cast<MainWindow*>(p);
    if (self->suppressControlEvents_) return;
    self->settings_.bandMapThisBand = gtk_check_button_get_active(b);
    self->bandMapDirty_ = true;
  }), this);
  gtk_box_append(GTK_BOX(head), bandMapThisBandCheck_);
  GtkWidget* collapse = sidebarCollapse_ = gtk_button_new_from_icon_name("pan-end-symbolic");
  gtk_widget_add_css_class(collapse, "flat");
  gtk_actionable_set_action_name(GTK_ACTIONABLE(collapse), "win.bandmap");
  gtk_widget_set_tooltip_text(collapse, "Collapse the band map (reopen with the sidebar button in the header bar)");
  gtk_box_append(GTK_BOX(head), collapse);
  gtk_box_append(GTK_BOX(bandMapBox_), head);
  GtkWidget* clusterPage = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_stack_add_titled(GTK_STACK(sideStack_), clusterPage, "cluster", "Cluster");
  bandMapStatus_ = gtk_label_new("cluster off");
  gtk_widget_add_css_class(bandMapStatus_, "caption");
  gtk_widget_add_css_class(bandMapStatus_, "dim-label");
  gtk_label_set_xalign(GTK_LABEL(bandMapStatus_), 0.f);
  gtk_label_set_ellipsize(GTK_LABEL(bandMapStatus_), PANGO_ELLIPSIZE_END);
  gtk_box_append(GTK_BOX(clusterPage), bandMapStatus_);
  GtkWidget* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(scroll, TRUE);
  bandMapList_ = gtk_list_box_new();
  gtk_list_box_set_selection_mode(GTK_LIST_BOX(bandMapList_), GTK_SELECTION_NONE);
  gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(bandMapList_), TRUE);
  gtk_widget_add_css_class(bandMapList_, "boxed-list");
  g_signal_connect(bandMapList_, "row-activated", G_CALLBACK(onSpotActivated), this);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), bandMapList_);
  gtk_box_append(GTK_BOX(clusterPage), scroll);
  clusterEntry_ = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(clusterEntry_), "cluster command, e.g. sh/dx 20");
  g_signal_connect(clusterEntry_, "activate", G_CALLBACK(+[](GtkEntry* e, gpointer p) {
    auto* self = static_cast<MainWindow*>(p);
    std::string cmd = gtk_editable_get_text(GTK_EDITABLE(e));
    if (cmd.empty()) return;
    if (!self->cluster_.connected()) { self->toast("Cluster not connected"); return; }
    self->cluster_.send(cmd);
    gtk_editable_set_text(GTK_EDITABLE(e), "");
  }), this);
  gtk_box_append(GTK_BOX(clusterPage), clusterEntry_);

  // Skimmer page: every station decoded across the passband.
  GtkWidget* skimPage = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_stack_add_titled(GTK_STACK(sideStack_), skimPage, "skimmer", "Skimmer");
  skimStatus_ = gtk_label_new("skimmer off (menu or Preferences → Decoders)");
  gtk_widget_add_css_class(skimStatus_, "caption");
  gtk_widget_add_css_class(skimStatus_, "dim-label");
  gtk_label_set_xalign(GTK_LABEL(skimStatus_), 0.f);
  gtk_label_set_ellipsize(GTK_LABEL(skimStatus_), PANGO_ELLIPSIZE_END);
  GtkWidget* skimHead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_hexpand(skimStatus_, TRUE);
  gtk_box_append(GTK_BOX(skimHead), skimStatus_);
  GtkWidget* skimCq = gtk_check_button_new_with_label("CQ only");
  gtk_widget_set_tooltip_text(skimCq, "Only stations calling CQ, not those answering them");
  gtk_check_button_set_active(GTK_CHECK_BUTTON(skimCq), settings_.skimmerCqOnly);
  g_signal_connect(skimCq, "toggled", G_CALLBACK(+[](GtkCheckButton* b, gpointer p) {
    auto* self = static_cast<MainWindow*>(p);
    self->settings_.skimmerCqOnly = gtk_check_button_get_active(b);
    self->settings_.save();
    self->skimDirty_ = true;
    self->rebuildSkimList();
  }), this);
  gtk_box_append(GTK_BOX(skimHead), skimCq);
  gtk_box_append(GTK_BOX(skimPage), skimHead);
  GtkWidget* skimScroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(skimScroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(skimScroll, TRUE);
  skimList_ = gtk_list_box_new();
  gtk_list_box_set_selection_mode(GTK_LIST_BOX(skimList_), GTK_SELECTION_NONE);
  gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(skimList_), TRUE);
  gtk_widget_add_css_class(skimList_, "boxed-list");
  g_signal_connect(skimList_, "row-activated", G_CALLBACK(onSkimActivated), this);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(skimScroll), skimList_);
  gtk_box_append(GTK_BOX(skimPage), skimScroll);
  gtk_box_append(GTK_BOX(bandMapBox_), sideStack_);
  return bandMapBox_;
}

void MainWindow::onSkimmerToggled(GSimpleAction*, GVariant*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  self->settings_.skimmerEnabled = !self->settings_.skimmerEnabled;
  self->applyDecoderSettings();
  if (self->settings_.skimmerEnabled) {
    self->settings_.bandMapVisible = true;
    self->setBandMapVisible(true);
    gtk_stack_set_visible_child_name(GTK_STACK(self->sideStack_), "skimmer");
  }
}

void MainWindow::onSkimmerText(const SkimmerTextEvent& e) {
  int64_t now = g_get_monotonic_time();
  // The same station is the one on the same radio frequency: after a QSY, another one
  // can be heard where it was in the audio.
  // In PSK the event carries the carrier a decoder sits on: two signals are at least a
  // symbol rate apart, and AFC moves one by less than that.
  const double rf = audioMarkRadioFrequency(e.markHz);
  const double sameStationHz = psk() ? 0.6 * pskBaud(settings_.rxMode) : settings_.skimmerStepHz + 5;
  SkimEntry* hit = nullptr;
  for (auto& s : skim_)
    if (std::fabs(s.rfHz - rf) <= sameStationHz) { hit = &s; break; }
  if (!hit) {
    skim_.push_back({rf, "", "", "", now, e.quality});
    hit = &skim_.back();
  }
  hit->rfHz = 0.8 * hit->rfHz + 0.2 * rf;
  const double markHz = radioFrequencyAudioMark(hit->rfHz);
  hit->lastSeen = now;
  hit->quality = e.quality;
  for (char c : e.text) hit->text.push_back(c == '\n' || c == '\r' ? ' ' : c);
  if (hit->text.size() > 160) hit->text.erase(0, hit->text.size() - 160);
  for (const auto& [pos, len] : findCallsigns(hit->text)) hit->call = upper(hit->text.substr(pos, len));
  // A station running a frequency keeps it: once heard calling CQ it stays this entry's
  // runner, through QSOs whose copy loses the CQ ("CQ W9TD" can arrive as "CQ9TD"), until
  // another station is heard calling CQ here or the entry ages out.
  if (std::string r = cqCall(hit->text, settings_.myCall); !r.empty()) hit->runner = r;
  skimDirty_ = true;
  labelSkimmed(hit->text, markHz);
  spotSkimmed(hit->text, markHz);
}

// Label the station a skimmer channel identifies on the waterfall: when it is first
// identified, when what it is doing changes (starts calling CQ or you), when it moves,
// and every 20 s while it is still heard, so its trace stays labelled as it scrolls.
void MainWindow::labelSkimmed(const std::string& text, double markHz) {
  if (!settings_.skimmerWaterfallCalls) return;
  bool cq = false;
  const std::string recent = text.size() > 90 ? text.substr(text.size() - 90) : text;
  // The spot feed's rules: no noise. Marked as calling CQ only when it is the station
  // calling, not one answering it on its frequency (issue #51).
  const std::string runner = cqCall(recent, settings_.myCall);
  std::string call = spottableCall(recent, settings_.myCall);
  if (call.empty()) call = runner;
  if (call.empty()) return;
  cq = !runner.empty() && call == runner;
  using K = Waterfall::LabelKind;
  std::string my = upper(settings_.myCall);
  K kind = K::Normal;
  if (!my.empty() && upper(recent).find(my) != std::string::npos) kind = K::ToMe;
  else if (cq) kind = K::Cq;
  else if (log_.isOpen() && log_.isDupe(call, bandForFrequency(dialFreqHz()), modeName())) kind = K::Dupe;
  int64_t now = g_get_monotonic_time();
  auto it = wfLabels_.find(call);
  if (it != wfLabels_.end() && it->second.kind == static_cast<int>(kind) && std::fabs(it->second.markHz - markHz) < 30 &&
      now - it->second.at < 20 * G_USEC_PER_SEC)
    return;
  if (wfLabels_.size() > 2000) wfLabels_.clear();
  wfLabels_[call] = {markHz, static_cast<int>(kind), now};
  wf_.addCallLabel(markHz, call, kind);
}

// Tune the decoders to a skimmed station and take its callsign (Skimmer list or waterfall label).
void MainWindow::tuneToSkimmed(double markHz, const std::string& call) {
  if (audioMode()) {
    setPskCarrier(markHz, true);   // the carrier, in PSK
  } else if (fixedToneRtty()) {
    if (tx_.transmitting()) { toast("Not while transmitting"); return; }
    if (!rigState_.connected || rigState_.freqHz <= 0) { toast("Waiting for rig frequency"); return; }
    double delta = markHz - activeRtty().markFreq;
    if (std::fabs(delta) >= 1.0) setDial(std::round(rigState_.freqHz + (lsbLike() ? -delta : delta)));
    rx_.resetAfc();
  } else {
    settings_.rtty = settings_.rtty.withMarkInUse(std::round(markHz), sidebandSwap());
    applyRttyParams(true);
    syncControlsFromSettings();
  }
  if (!call.empty() && !tx_.transmitting()) {
    gtk_editable_set_text(GTK_EDITABLE(callEntry_), call.c_str());
    setAutoCq(false);
  }
}

// ------------------------------------------------- skimmer spot feed (telnet)

void MainWindow::openSpotServer() {
  spotServer_.stop();
  sentSpots_.clear();
  if (!settings_.spotServerEnabled) return;
  std::string err;
  if (!spotServer_.start(settings_.spotServerBind, static_cast<uint16_t>(settings_.spotServerPort), settings_.myCall, err))
    toast("Spot feed: " + err);
}

// `text` is what one skimmer channel has decoded lately. Spot the station it names, once
// every few minutes unless it has moved.
void MainWindow::spotSkimmed(const std::string& text, double markHz) {
  if ((!spotServer_.running() && !pskr_.isOpen()) || tx_.transmitting()) return;
  // Only the recent text: an earlier station on the same frequency is not spotted again.
  const std::string recent = text.size() > 90 ? text.substr(text.size() - 90) : text;
  const std::string runner = cqCall(recent, settings_.myCall);
  std::string heard = spottableCall(recent, settings_.myCall);
  if (heard.empty()) heard = runner;
  if (heard.empty()) return;
  double rf = audioMarkRadioFrequency(markHz);   // RTTY is spotted on its mark frequency, PSK on its carrier
  if (rf <= 0) return;
  // PSK Reporter is public: report only frequencies read from the rig, not the manual dial.
  // It reports every station heard.
  if (rigState_.connected) pskr_.add(heard, rf, modeName(), static_cast<uint32_t>(g_get_real_time() / G_USEC_PER_SEC));
  if (!spotServer_.running()) return;
  // The spot feed fills a logger's band map: by default only the stations calling CQ (issue #51).
  const std::string call = settings_.spotServerCqOnly ? runner : heard;
  if (call.empty()) return;
  const bool cq = !runner.empty() && call == runner;
  int64_t now = g_get_monotonic_time();
  auto it = sentSpots_.find(call);
  if (it != sentSpots_.end() && now - it->second.at < 300 * G_USEC_PER_SEC && std::fabs(it->second.freqHz - rf) < 500) return;
  if (sentSpots_.size() > 2000) sentSpots_.clear();
  sentSpots_[call] = {rf, now};
  char comment[40];
  if (audioMode()) snprintf(comment, sizeof comment, "%s%s", modeName(), cq ? "  CQ" : "");
  else snprintf(comment, sizeof comment, "RTTY  %d BPS%s", static_cast<int>(std::lround(settings_.rtty.baud)), cq ? "  CQ" : "");
  spotServer_.spot(call, rf, comment);
}

// ------------------------------------------------------------- PSK Reporter

void MainWindow::openPskReporter() {
  pskr_.close(static_cast<uint32_t>(g_get_real_time() / G_USEC_PER_SEC));
  pskrRxText_.clear();
  if (!settings_.pskReporterEnabled) return;
  PskReceiverInfo rx{upper(settings_.myCall), settings_.myGrid, std::string("gtty ") + gtty::version()};
  std::string err;
  if (!pskr_.open(rx, err)) toast("PSK Reporter: " + err);
}

// One character from the primary decoder. At each word boundary, report the station the
// recent text identifies, by the same rules as the Skimmer's spots.
void MainWindow::pskReportRx(char c) {
  if (!pskr_.isOpen() || !rigState_.connected) return;   // see spotSkimmed()
  pskrRxText_.push_back(c == '\n' || c == '\r' ? ' ' : c);
  if (pskrRxText_.size() > 90) pskrRxText_.erase(0, pskrRxText_.size() - 90);
  if (pskrRxText_.back() != ' ' || tx_.transmitting()) return;
  std::string call = spottableCall(pskrRxText_, settings_.myCall);
  if (call.empty()) return;
  double rf = audioMarkRadioFrequency(tunedAudioHz());
  if (rf > 0) pskr_.add(call, rf, modeName(), static_cast<uint32_t>(g_get_real_time() / G_USEC_PER_SEC));
}

void MainWindow::ageSkim() {
  int64_t cutoff = g_get_monotonic_time() - 90 * G_USEC_PER_SEC;
  size_t before = skim_.size();
  skim_.erase(std::remove_if(skim_.begin(), skim_.end(), [&](const SkimEntry& s) { return s.lastSeen < cutoff; }), skim_.end());
  if (skim_.size() != before) skimDirty_ = true;
}

void MainWindow::rebuildSkimList() {
  if (!skimDirty_) return;
  skimDirty_ = false;
  skimRebuiltAt_ = g_get_monotonic_time();
  while (GtkWidget* c = gtk_widget_get_first_child(skimList_)) gtk_list_box_remove(GTK_LIST_BOX(skimList_), c);
  std::sort(skim_.begin(), skim_.end(), [](const SkimEntry& a, const SkimEntry& b) { return a.rfHz < b.rfHz; });
  int64_t now = g_get_monotonic_time();
  for (size_t i = 0; i < skim_.size(); ++i) {
    const SkimEntry& s = skim_[i];
    if (settings_.skimmerCqOnly && s.runner.empty()) continue;
    const std::string& shownCall = settings_.skimmerCqOnly ? s.runner : s.call;
    const double rf = s.rfHz;
    const double markHz = radioFrequencyAudioMark(rf);
    const bool inAudio = markHz >= settings_.waterfallLoHz && markHz <= settings_.waterfallHiHz;
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget* top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    char f[32];
    snprintf(f, sizeof f, "%8.1f", rf / 1000.0);
    GtkWidget* freq = gtk_label_new(f);
    gtk_widget_add_css_class(freq, "spot-freq");
    gtk_widget_set_tooltip_text(freq, inAudio ? (std::to_string(static_cast<int>(std::lround(markHz))) + " Hz mark tone").c_str()
                                              : "Outside the receiver's audio since a QSY");
    gtk_box_append(GTK_BOX(top), freq);
    GtkWidget* call = gtk_label_new(shownCall.empty() ? "?" : shownCall.c_str());
    gtk_widget_add_css_class(call, "spot-call");
    gtk_label_set_xalign(GTK_LABEL(call), 0.f);
    gtk_widget_set_hexpand(call, TRUE);
    gtk_box_append(GTK_BOX(top), call);
    char age[16];
    snprintf(age, sizeof age, "%lds", static_cast<long>((now - s.lastSeen) / G_USEC_PER_SEC));
    GtkWidget* when = gtk_label_new(age);
    gtk_widget_add_css_class(when, "caption");
    gtk_widget_add_css_class(when, "dim-label");
    gtk_box_append(GTK_BOX(top), when);
    gtk_box_append(GTK_BOX(box), top);
    std::string tail = s.text.size() > 48 ? s.text.substr(s.text.size() - 48) : s.text;
    GtkWidget* info = gtk_label_new(tail.c_str());
    gtk_widget_add_css_class(info, "caption");
    gtk_widget_add_css_class(info, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(info), 0.f);
    gtk_label_set_ellipsize(GTK_LABEL(info), PANGO_ELLIPSIZE_START);
    gtk_box_append(GTK_BOX(box), info);
    GtkWidget* row = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
    g_object_set_data(G_OBJECT(row), "skim-index", GINT_TO_POINTER(static_cast<int>(i)));
    if (!shownCall.empty() && log_.isOpen()) {
      if (log_.isDupe(shownCall, bandForFrequency(dialFreqHz()), modeName())) gtk_widget_add_css_class(row, "spot-dupe");
      else if (log_.find(shownCall).empty()) gtk_widget_add_css_class(row, "spot-new");
    }
    std::string tip = inAudio ? "Click: tune the decoders to this signal and take the callsign"
                              : "Click: QSY the rig onto this station and take the callsign";
    if (!shownCall.empty() && cty_.loaded()) {
      const CountryInfo c = cty_.lookup(shownCall);
      if (c.found) tip = c.name + ", " + c.continent + ", zone " + std::to_string(c.cqZone) + "\n" + tip;
    }
    gtk_widget_set_tooltip_text(row, tip.c_str());
    gtk_list_box_append(GTK_LIST_BOX(skimList_), row);
  }
}

void MainWindow::onSkimActivated(GtkListBox*, GtkListBoxRow* row, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "skim-index"));
  if (idx < 0 || idx >= static_cast<int>(self->skim_.size())) return;
  SkimEntry s = self->skim_[idx];
  if (self->settings_.skimmerCqOnly && !s.runner.empty()) s.call = s.runner;   // the call the row shows
  const double markHz = self->radioFrequencyAudioMark(s.rfHz);
  if (!self->fixedToneRtty() && markHz >= self->settings_.waterfallLoHz && markHz <= self->settings_.waterfallHiHz) {
    self->tuneToSkimmed(markHz, s.call);
    return;
  }
  // Heard before a QSY and out of the audio now (or fixed-tone FSK): put the dial where it lands on the tones in use.
  if (self->tx_.transmitting()) { self->toast("Not while transmitting"); return; }
  const double tone = self->audioMode() ? self->settings_.pskCarrierHz : self->activeRtty().markFreq;
  self->setDial(dialForMarkRadioFrequency(s.rfHz, self->rigState_.connected ? self->rigState_.mode : "", self->lsbLike(), tone));
  if (self->fixedToneRtty()) {
    self->rx_.resetAfc();
    if (!s.call.empty()) {
      gtk_editable_set_text(GTK_EDITABLE(self->callEntry_), s.call.c_str());
      self->setAutoCq(false);
    }
  } else {
    self->tuneToSkimmed(tone, s.call);
  }
}

void MainWindow::openCluster() {
  cluster_.stop();
  spots_.clear();
  bandMapDirty_ = true;
  ClusterConfig c;
  c.enabled = settings_.clusterEnabled;
  c.host = settings_.clusterHost;
  c.port = settings_.clusterPort;
  c.login = settings_.clusterLogin.empty() ? settings_.myCall : settings_.clusterLogin;
  c.commands = settings_.clusterCommands;
  if (c.enabled && c.login.empty()) { toast("Cluster: set your callsign in Preferences → Station"); c.enabled = false; }
  cluster_.onSpot = [this](const Spot& s) { events_.push(ClusterSpotEvent{s}); };
  cluster_.onStatus = [this](bool on, const std::string& info) { events_.push(ClusterStatusEvent{on, info}); };
  cluster_.onLine = [this](const std::string& line) { events_.push(ClusterLineEvent{line}); };
  cluster_.start(c);
  if (!c.enabled) gtk_label_set_text(GTK_LABEL(bandMapStatus_), "cluster off (Preferences → Cluster)");
  suppressControlEvents_ = true;
  gtk_check_button_set_active(GTK_CHECK_BUTTON(bandMapThisBandCheck_), settings_.bandMapThisBand);
  suppressControlEvents_ = false;
  openCallbook();
  openUploads();
}

// The sidebar sits at the end of the window or, with "Sidebar on the left", at the start.
// The main column is the child that takes up a change in the window's width either way.
void MainWindow::placeSidebar() {
  GtkPaned* paned = GTK_PANED(sidePaned_);
  const bool left = settings_.sidebarLeft;
  GtkWidget* start = left ? bandMapBox_ : mainBox_;
  GtkWidget* end = left ? mainBox_ : bandMapBox_;
  if (gtk_paned_get_start_child(paned) != start) {
    // A divider that was dragged keeps the sidebar's width on the other side.
    gboolean dragged = FALSE;
    g_object_get(paned, "position-set", &dragged, nullptr);
    const int total = gtk_widget_get_width(sidePaned_);
    const int position = gtk_paned_get_position(paned);
    g_object_ref(mainBox_);
    g_object_ref(bandMapBox_);
    gtk_paned_set_start_child(paned, nullptr);
    gtk_paned_set_end_child(paned, nullptr);
    gtk_paned_set_start_child(paned, start);
    gtk_paned_set_end_child(paned, end);
    g_object_unref(mainBox_);
    g_object_unref(bandMapBox_);
    if (dragged && total > 0 && gtk_widget_get_visible(bandMapBox_)) gtk_paned_set_position(paned, total - position - 1);
  }
  gtk_paned_set_resize_start_child(paned, !left);
  gtk_paned_set_resize_end_child(paned, left);
  gtk_widget_set_margin_start(bandMapBox_, left ? 6 : 4);
  gtk_widget_set_margin_end(bandMapBox_, left ? 4 : 6);
  if (sidebarButton_) gtk_button_set_icon_name(GTK_BUTTON(sidebarButton_), left ? "sidebar-show-symbolic" : "sidebar-show-right-symbolic");
  if (sidebarCollapse_) gtk_button_set_icon_name(GTK_BUTTON(sidebarCollapse_), left ? "pan-start-symbolic" : "pan-end-symbolic");
}

void MainWindow::setBandMapVisible(bool on) {
  gtk_widget_set_visible(bandMapBox_, on);
  if (bandMapAction_) g_simple_action_set_state(bandMapAction_, g_variant_new_boolean(on));
}

// Modem-only view: when a contest logger drives gtty over XML-RPC it has its
// own band switching, macros and log entry, so those rows are only clutter.
// The band map / Skimmer sidebar stays as it is: it shows until it is hidden by hand.
void MainWindow::setModemOnly(bool on) {
  // Auto CQ repeats a macro of gtty's own; with a logger in charge the logger does that.
  for (GtkWidget* w : {bandBar_, macroBar_, logRow_, autoCqCheck_})
    if (w) gtk_widget_set_visible(w, !on);
  if (modemOnlyAction_) g_simple_action_set_state(modemOnlyAction_, g_variant_new_boolean(on));
}

void MainWindow::onModemOnlyToggled(GSimpleAction*, GVariant*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  self->settings_.modemOnly = !self->settings_.modemOnly;
  self->setModemOnly(self->settings_.modemOnly);
}

void MainWindow::onBandMapToggled(GSimpleAction*, GVariant*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  self->settings_.bandMapVisible = !self->settings_.bandMapVisible;
  self->setBandMapVisible(self->settings_.bandMapVisible);
}

void MainWindow::addSpot(const Spot& s) {
  for (auto& o : spots_) {
    if (o.call == s.call && std::fabs(o.freqHz - s.freqHz) < 1500) {
      o = s;
      std::sort(spots_.begin(), spots_.end(), [](const Spot& a, const Spot& b) { return a.freqHz < b.freqHz; });
      bandMapDirty_ = true;
      return;
    }
  }
  spots_.insert(std::upper_bound(spots_.begin(), spots_.end(), s,
                                 [](const Spot& a, const Spot& b) { return a.freqHz < b.freqHz; }), s);
  if (spots_.size() > 400) ageSpots();
  // Every spot is kept and the list filtered when it is drawn, so the filter can follow the mode: a cap for a busy node.
  if (spots_.size() > 2000) {
    auto oldest = std::min_element(spots_.begin(), spots_.end(), [](const Spot& a, const Spot& b) { return a.receivedAt < b.receivedAt; });
    spots_.erase(oldest);
  }
  bandMapDirty_ = true;
}

void MainWindow::ageSpots() {
  int64_t cutoff = g_get_real_time() / G_USEC_PER_SEC - static_cast<int64_t>(settings_.clusterMaxAgeMin) * 60;
  size_t before = spots_.size();
  spots_.erase(std::remove_if(spots_.begin(), spots_.end(), [&](const Spot& s) { return s.receivedAt < cutoff; }), spots_.end());
  if (spots_.size() != before) bandMapDirty_ = true;
}

void MainWindow::rebuildBandMap() {
  bandMapDirty_ = false;
  bandMapRebuiltAt_ = g_get_monotonic_time();
  while (GtkWidget* c = gtk_widget_get_first_child(bandMapList_)) gtk_list_box_remove(GTK_LIST_BOX(bandMapList_), c);
  std::string band = bandForFrequency(dialFreqHz());
  for (size_t i = 0; i < spots_.size(); ++i) {
    const Spot& s = spots_[i];
    std::string spotBand = bandForFrequency(s.freqHz);
    if (settings_.bandMapThisBand && spotBand != band) continue;
    if (settings_.clusterRttyOnly && !spotMatchesMode(s, modemInfo(settings_.rxMode).kind)) continue;
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget* top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    char f[24];
    snprintf(f, sizeof f, "%8.1f", s.freqHz / 1000.0);
    GtkWidget* freq = gtk_label_new(f);
    gtk_widget_add_css_class(freq, "spot-freq");
    gtk_box_append(GTK_BOX(top), freq);
    GtkWidget* call = gtk_label_new(s.call.c_str());
    gtk_widget_add_css_class(call, "spot-call");
    gtk_label_set_xalign(GTK_LABEL(call), 0.f);
    gtk_widget_set_hexpand(call, TRUE);
    gtk_box_append(GTK_BOX(top), call);
    GtkWidget* when = gtk_label_new(s.timeUtc.c_str());
    gtk_widget_add_css_class(when, "caption");
    gtk_widget_add_css_class(when, "dim-label");
    gtk_box_append(GTK_BOX(top), when);
    gtk_box_append(GTK_BOX(box), top);
    std::string sub = s.comment.empty() ? "de " + s.spotter : s.comment + "  de " + s.spotter;
    GtkWidget* info = gtk_label_new(sub.c_str());
    gtk_widget_add_css_class(info, "caption");
    gtk_widget_add_css_class(info, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(info), 0.f);
    gtk_label_set_ellipsize(GTK_LABEL(info), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(box), info);
    GtkWidget* row = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
    g_object_set_data(G_OBJECT(row), "spot-index", GINT_TO_POINTER(static_cast<int>(i)));
    if (log_.isOpen()) {
      if (log_.isDupe(s.call, spotBand, modeName())) gtk_widget_add_css_class(row, "spot-dupe");
      else if (log_.find(s.call).empty()) gtk_widget_add_css_class(row, "spot-new");
    }
    gtk_widget_set_tooltip_text(row, "Click: QSY to the spot and take the callsign");
    gtk_list_box_append(GTK_LIST_BOX(bandMapList_), row);
  }
}

void MainWindow::onSpotActivated(GtkListBox*, GtkListBoxRow* row, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "spot-index"));
  if (idx < 0 || idx >= static_cast<int>(self->spots_.size())) return;
  const Spot s = self->spots_[idx];
  if (self->tx_.transmitting()) { self->toast("Not while transmitting"); return; }
  // A spot gives where the signal is: in RTTY that is the dial (the mark, in the rig's RTTY
  // mode); a PSK or Olivia signal is the cursor's audio frequency away from it.
  const double offset = self->audioMode() ? self->settings_.pskCarrierHz : 0.0;
  self->setDial(self->lsbLike() ? s.freqHz + offset : s.freqHz - offset);
  gtk_editable_set_text(GTK_EDITABLE(self->callEntry_), s.call.c_str());
  self->setAutoCq(false);
  gtk_widget_grab_focus(self->callEntry_);
}

}  // namespace gtty
