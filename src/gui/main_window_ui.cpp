// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// MainWindow: building the widgets, actions, shortcuts and CSS.
#include "core/version.h"
#include "main_window_impl.h"

namespace gtty {

// ---------------------------------------------------------------- UI build

void MainWindow::buildUi(AdwApplication* app) {
  window_ = adw_application_window_new(GTK_APPLICATION(app));
  gtk_window_set_title(GTK_WINDOW(window_), "gtty");
  gtk_window_set_default_size(GTK_WINDOW(window_), 1100, 820);
  g_signal_connect(window_, "close-request", G_CALLBACK(onCloseRequest), this);

  GtkWidget* toolbar = adw_toolbar_view_new();
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), buildHeader());

  GtkWidget* vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_margin_start(vbox, 6);
  gtk_widget_set_margin_end(vbox, 6);
  gtk_widget_set_margin_bottom(vbox, 4);

  // Top: waterfall + scope column
  GtkWidget* top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_box_append(GTK_BOX(top), wf_.widget());
  gtk_box_append(GTK_BOX(top), buildScopeColumn());
  gtk_widget_set_size_request(top, -1, 230);

  // Middle: RX panes / TX pane in a vertical paned
  GtkWidget* paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
  gtk_widget_set_vexpand(paned, TRUE);
  gtk_paned_set_start_child(GTK_PANED(paned), buildRxPanes());
  gtk_paned_set_end_child(GTK_PANED(paned), buildTxPane());
  gtk_paned_set_resize_start_child(GTK_PANED(paned), TRUE);
  gtk_paned_set_resize_end_child(GTK_PANED(paned), FALSE);
  gtk_paned_set_shrink_end_child(GTK_PANED(paned), FALSE);
  // The RX side may hold several engine panes; let it shrink so the TX pane always keeps its minimum.
  gtk_paned_set_shrink_start_child(GTK_PANED(paned), TRUE);
  gtk_paned_set_position(GTK_PANED(paned), 300);

  GtkWidget* outerPaned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
  gtk_widget_set_vexpand(outerPaned, TRUE);
  gtk_paned_set_start_child(GTK_PANED(outerPaned), top);
  gtk_paned_set_end_child(GTK_PANED(outerPaned), paned);
  gtk_paned_set_resize_start_child(GTK_PANED(outerPaned), FALSE);
  gtk_paned_set_shrink_start_child(GTK_PANED(outerPaned), FALSE);
  gtk_paned_set_position(GTK_PANED(outerPaned), 240);
  gtk_box_append(GTK_BOX(vbox), outerPaned);

  // Kept so the modem-only view can hide them.
  bandBar_ = buildBandBar();
  macroBar_ = buildMacroBar();
  logRow_ = buildLogRow();
  gtk_box_append(GTK_BOX(vbox), bandBar_);
  gtk_box_append(GTK_BOX(vbox), macroBar_);
  gtk_box_append(GTK_BOX(vbox), logRow_);
  gtk_box_append(GTK_BOX(vbox), buildControlRow());
  gtk_box_append(GTK_BOX(vbox), buildStatusBar());

  GtkWidget* hpaned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
  sidePaned_ = hpaned;
  mainBox_ = vbox;
  buildBandMap();
  gtk_paned_set_shrink_start_child(GTK_PANED(hpaned), FALSE);
  gtk_paned_set_shrink_end_child(GTK_PANED(hpaned), FALSE);
  placeSidebar();

  // A banner, not a toast, for audio trouble: without an input stream nothing
  // decodes and a four-second toast at start-up is easy to miss.
  audioBanner_ = adw_banner_new("");
  adw_banner_set_button_label(ADW_BANNER(audioBanner_), "Preferences");
  g_signal_connect(audioBanner_, "button-clicked", G_CALLBACK(+[](AdwBanner*, gpointer p) {
    auto* self = static_cast<MainWindow*>(p);
    gtk_widget_activate_action(self->window_, "win.prefs", nullptr);
  }), this);
  GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_append(GTK_BOX(content), audioBanner_);
  gtk_box_append(GTK_BOX(content), hpaned);
  gtk_widget_set_vexpand(hpaned, TRUE);

  toasts_ = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
  adw_toast_overlay_set_child(toasts_, content);
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), GTK_WIDGET(toasts_));
  adw_application_window_set_content(ADW_APPLICATION_WINDOW(window_), toolbar);

  wf_.onClickTune = [this](double hz) {
    if (audioMode()) { setPskCarrier(hz, true); return; }
    if (fixedToneRtty()) return;
    double half = settings_.rtty.shift / 2.0;
    double mark = settings_.rtty.reverse ? hz + half : hz - half;
    double lo = 100 + half, hi = Receiver::kInternalRate / 2 - 100 - half;
    mark = std::clamp(mark, settings_.rtty.reverse ? lo + half : lo, settings_.rtty.reverse ? hi + half : hi);
    settings_.rtty.markFreq = std::round(mark);
    applyRttyParams(true);
  };
  // A PSK signal is a few pixels wide and has to be tuned to within a quarter of its symbol
  // rate (some 8 Hz in PSK31): a click near one lands on its centre. Dragging places the cursor freely.
  // An Olivia signal that stands out of the noise is taken by the middle of its band; a weaker
  // one is found by the decoder, which looks a quarter of the width either side of the click.
  wf_.onClick = [this](double hz) {
    if (isPsk(settings_.rxMode)) setPskCarrier(wf_.signalCenterNear(hz, pskBaud(settings_.rxMode)), true);
    else if (isOlivia(settings_.rxMode)) setPskCarrier(wf_.bandCenterNear(hz, modemWidthHz(settings_.rxMode)), true);
    else if (fixedToneRtty()) wf_.onRightClickTune(hz);
    else wf_.onClickTune(hz);
  };
  wf_.onMiddleClick = [this](double hz) { toggleNotch(hz); };
  wf_.onZoom = [this](int factor) { setWaterfallZoom(factor); };
  wf_.radioFrequency = [this](double audioHz) { return dialFreqHz() > 0 ? audioMarkRadioFrequency(audioHz) : -1.0; };
  wf_.onLabelClick = [this](double markHz, const std::string& call) { tuneToSkimmed(markHz, call); };
  wf_.onNudge = [this](double deltaHz) {
    if (audioMode()) { setPskCarrier(carrierHz() + deltaHz / 5.0, true); return; }   // 2 Hz steps
    if (fixedToneRtty()) {
      if (tx_.transmitting()) { toast("Not while transmitting"); return; }
      if (!rigState_.connected || rigState_.freqHz <= 0) { toast("Waiting for rig frequency"); return; }
      queueQsy(std::round(rigState_.freqHz + (lsbLike() ? -deltaHz : deltaHz)));
      rx_.resetAfc();
      return;
    }
    settings_.rtty.markFreq = std::round(settings_.rtty.markFreq + deltaHz);
    applyRttyParams(true);
  };
  wf_.onRightClickTune = [this](double hz) {
    if (!rig_.isOpen()) { toast("Rig not connected"); return; }
    if (tx_.transmitting()) { toast("Not while transmitting"); return; }
    if (!rigState_.connected || rigState_.freqHz <= 0) { toast("Waiting for rig frequency"); return; }
    double delta = hz - (audioMode() ? carrierHz() : settings_.rtty.centerFreq());
    queueQsy(std::round(rigState_.freqHz + (lsbLike() ? -delta : delta)));
    rx_.resetAfc();
  };
}

GtkWidget* MainWindow::buildHeader() {
  GtkWidget* header = adw_header_bar_new();

  GtkWidget* titleBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
  freqLabel_ = gtk_label_new("--.---.--");
  gtk_widget_add_css_class(freqLabel_, "freq-display");
  modeLabel_ = gtk_label_new("");
  gtk_widget_add_css_class(modeLabel_, "dim-label");
  pttLabel_ = gtk_label_new("RX");
  gtk_widget_add_css_class(pttLabel_, "ptt-rx");
  gtk_box_append(GTK_BOX(titleBox), freqLabel_);
  gtk_box_append(GTK_BOX(titleBox), modeLabel_);
  gtk_box_append(GTK_BOX(titleBox), pttLabel_);
  warnBox_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_add_css_class(warnBox_, "warning");
  gtk_box_append(GTK_BOX(warnBox_), gtk_image_new_from_icon_name("dialog-warning-symbolic"));
  warnLabel_ = gtk_label_new("");
  gtk_box_append(GTK_BOX(warnBox_), warnLabel_);
  gtk_widget_set_visible(warnBox_, FALSE);
  gtk_box_append(GTK_BOX(titleBox), warnBox_);
  adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), titleBox);

  GMenu* menu = g_menu_new();
  g_menu_append(menu, "_Preferences", "win.prefs");
  profilesMenu_ = g_menu_new();
  g_menu_append_submenu(menu, "Con_figurations", G_MENU_MODEL(profilesMenu_));
  g_menu_append(menu, "Band _map", "win.bandmap");
  g_menu_append(menu, "S_kimmer", "win.skimmer");
  g_menu_append(menu, "Detach _XY scope", "win.detach-xy-scope");
  g_menu_append(menu, "Send CW _ID", "win.cw-id");
  g_menu_append(menu, "Reset _AFC", "win.reset-afc");
  g_menu_append(menu, "_Clear RX", "win.clear-rx");
  g_menu_append(menu, "Clear all _text", "win.clear-text");
  g_menu_append(menu, "Clear _notches", "win.clear-notches");
  g_menu_append(menu, "_Logbook…", "win.logbook");
  g_menu_append(menu, "_Export ADIF…", "win.export-adif");
  g_menu_append(menu, "Export Cab_rillo…", "win.export-cabrillo");
  g_menu_append(menu, "_Upload QSOs…", "win.upload-log");
  g_menu_append(menu, "_Help", "win.help");
  g_menu_append(menu, "_About gtty", "win.about");
  GtkWidget* mb = gtk_menu_button_new();
  gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(mb), "open-menu-symbolic");
  gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(mb), G_MENU_MODEL(menu));
  adw_header_bar_pack_end(ADW_HEADER_BAR(header), mb);

  // Band map (spots) sidebar toggle; mirrors the stateful win.bandmap action.
  GtkWidget* bmBtn = sidebarButton_ = gtk_toggle_button_new();
  gtk_button_set_icon_name(GTK_BUTTON(bmBtn), settings_.sidebarLeft ? "sidebar-show-symbolic" : "sidebar-show-right-symbolic");
  gtk_actionable_set_action_name(GTK_ACTIONABLE(bmBtn), "win.bandmap");
  gtk_widget_set_tooltip_text(bmBtn, "Show or hide the band map (DX cluster spots)");
  adw_header_bar_pack_end(ADW_HEADER_BAR(header), bmBtn);

  GtkWidget* prefsBtn = gtk_button_new_from_icon_name("emblem-system-symbolic");
  gtk_actionable_set_action_name(GTK_ACTIONABLE(prefsBtn), "win.prefs");
  gtk_widget_set_tooltip_text(prefsBtn, "Preferences (Ctrl+,)");
  adw_header_bar_pack_start(ADW_HEADER_BAR(header), prefsBtn);
  return header;
}

GtkWidget* MainWindow::buildScopeColumn() {
  // Narrow column: just wide enough for the tuning eye, so the waterfall gets the rest.
  GtkWidget* col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_size_request(col, 128, -1);
  gtk_widget_set_hexpand(col, FALSE);   // explicit: stops the hexpand of inner labels propagating up
  gtk_box_append(GTK_BOX(col), scope_.widget());
  afcLabel_ = gtk_label_new("AFC 0 Hz");
  gtk_widget_add_css_class(afcLabel_, "caption");
  gtk_box_append(GTK_BOX(col), afcLabel_);
  imdLabel_ = gtk_label_new("IMD —");
  gtk_widget_add_css_class(imdLabel_, "caption");
  gtk_widget_set_tooltip_text(imdLabel_, "Intermodulation distortion of the PSK signal tuned in, measured while it idles (between words, or in its preamble): "
                                         "how far its third-order products are under its two tones. -24 dB or better is a clean signal; "
                                         "worse is an overdriven transmitter. No reading on a weak signal, where it would be the noise");
  gtk_widget_set_visible(imdLabel_, FALSE);
  gtk_box_append(GTK_BOX(col), imdLabel_);
  // Quality bar with the squelch gate drawn on it: both are on the same 0..1 scale, so the
  // operator sees where the slider sits against the signal. Green fill = text passes; grey = muted.
  qualityBar_ = gtk_drawing_area_new();
  gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(qualityBar_), 10);
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(qualityBar_), drawQuality, this, nullptr);
  updateQualityTooltip();
  gtk_box_append(GTK_BOX(col), qualityBar_);
  levelBar_ = gtk_level_bar_new();
  gtk_level_bar_add_offset_value(GTK_LEVEL_BAR(levelBar_), GTK_LEVEL_BAR_OFFSET_HIGH, 0.9);
  // Rig receiver filter controls (enabled while a rig is connected).
  rigCtlBox_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  {
    GtkWidget* r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget* l1 = gtk_label_new("Filter");
    gtk_widget_add_css_class(l1, "caption");
    gtk_widget_set_hexpand(l1, TRUE);
    gtk_label_set_xalign(GTK_LABEL(l1), 0.f);
    gtk_box_append(GTK_BOX(r1), l1);
    filterDrop_ = gtk_drop_down_new_from_strings(kFilterNames);
    gtk_widget_set_tooltip_text(filterDrop_, "Rig receiver filter width (Hz)");
    g_signal_connect(filterDrop_, "notify::selected", G_CALLBACK(onFilterNotify), this);
    gtk_box_append(GTK_BOX(r1), filterDrop_);
    gtk_box_append(GTK_BOX(rigCtlBox_), r1);
    ifShiftRow_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget* l2 = gtk_label_new("IF shift");
    gtk_widget_add_css_class(l2, "caption");
    gtk_widget_set_hexpand(l2, TRUE);
    gtk_label_set_xalign(GTK_LABEL(l2), 0.f);
    gtk_box_append(GTK_BOX(ifShiftRow_), l2);
    ifShiftSpin_ = gtk_spin_button_new_with_range(-1500, 1500, 50);
    // A new spin button sits on its minimum; until the rig reports its IF shift, show none.
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ifShiftSpin_), 0);
    gtk_editable_set_width_chars(GTK_EDITABLE(ifShiftSpin_), 4);
    gtk_widget_set_tooltip_text(ifShiftSpin_, "Rig IF shift / passband tuning (Hz)");
    g_signal_connect(ifShiftSpin_, "value-changed", G_CALLBACK(onIfShiftChanged), this);
    gtk_box_append(GTK_BOX(ifShiftRow_), ifShiftSpin_);
    gtk_box_append(GTK_BOX(rigCtlBox_), ifShiftRow_);
    gtk_widget_set_sensitive(rigCtlBox_, FALSE);
    gtk_widget_set_visible(ifShiftRow_, FALSE);
  }
  gtk_widget_set_tooltip_text(levelBar_, "Audio input level");
  gtk_box_append(GTK_BOX(col), levelBar_);
  gtk_box_append(GTK_BOX(col), rigCtlBox_);
  // Squelch sits under the rig filter controls but outside rigCtlBox_, so it stays usable without a rig.
  {
    GtkWidget* r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget* l = gtk_label_new("Squelch");
    gtk_widget_add_css_class(l, "caption");
    gtk_label_set_xalign(GTK_LABEL(l), 0.f);
    gtk_box_append(GTK_BOX(r), l);
    squelchScale_ = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.02);
    gtk_widget_set_hexpand(squelchScale_, TRUE);
    gtk_scale_set_draw_value(GTK_SCALE(squelchScale_), FALSE);
    gtk_widget_set_tooltip_text(squelchScale_, "Mute decoder output below this signal quality; fully left is off");
    g_signal_connect(squelchScale_, "value-changed", G_CALLBACK(onControlChanged), this);
    gtk_box_append(GTK_BOX(r), squelchScale_);
    gtk_box_append(GTK_BOX(col), r);
  }
  // CW: the sending speed and the pitch, at hand while working a station.
  {
    cwRow_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    auto row = [&](const char* title, double lo, double hi, double step, const char* tip, GCallback changed) {
      GtkWidget* r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
      GtkWidget* l = gtk_label_new(title);
      gtk_widget_add_css_class(l, "caption");
      gtk_widget_set_hexpand(l, TRUE);
      gtk_label_set_xalign(GTK_LABEL(l), 0.f);
      gtk_box_append(GTK_BOX(r), l);
      GtkWidget* spin = gtk_spin_button_new_with_range(lo, hi, step);
      gtk_editable_set_width_chars(GTK_EDITABLE(spin), 4);
      gtk_widget_set_tooltip_text(spin, tip);
      g_signal_connect(spin, "value-changed", changed, this);
      gtk_box_append(GTK_BOX(r), spin);
      gtk_box_append(GTK_BOX(cwRow_), r);
      return spin;
    };
    cwWpmSpin_ = row("Speed", 5, 60, 1, "CW sending speed in words per minute; takes effect at once, also while sending. The speed of the station being read is in the AFC readout", G_CALLBACK(onCwWpmChanged));
    cwPitchSpin_ = row("Pitch", 200, 3800, 10, "CW pitch in Hz: the audio frequency of the station to read, and of the tone sent as audio, which follows at once, also while sending. A click on the waterfall sets it as well; with the rig in CW, set it to the rig's pitch", G_CALLBACK(onCwPitchChanged));
    GtkWidget* zb = gtk_button_new_with_label("Zero beat");
    gtk_widget_set_tooltip_text(zb, "Tune to the strongest station within 300 Hz of the cursor (Ctrl+B). With a rig connected the dial moves until the station is heard on the Pitch; without one the cursor moves onto the station");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(zb), "win.zero-beat");
    gtk_box_append(GTK_BOX(cwRow_), zb);
    gtk_widget_set_visible(cwRow_, FALSE);
    gtk_box_append(GTK_BOX(col), cwRow_);
  }
  return col;
}

void MainWindow::drawQuality(GtkDrawingArea* area, cairo_t* cr, int w, int h, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  GdkRGBA fg;
  gtk_widget_get_color(GTK_WIDGET(area), &fg);
  const double r = 3;
  auto rounded = [&](double x0, double width) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x0 + width - r, r, r, -M_PI / 2, 0);
    cairo_arc(cr, x0 + width - r, h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x0 + r, h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x0 + r, r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
  };
  // Trough, then clip so the fill and gate stay inside its rounded ends.
  rounded(0, w);
  cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.15);
  cairo_fill_preserve(cr);
  cairo_clip(cr);
  const float gate = self->settings_.squelch;
  const bool open = gate <= 0 || !self->squelched_;
  // The region below the gate is shaded: a signal whose fill ends in it is muted.
  if (gate > 0) {
    cairo_set_source_rgba(cr, 0.82, 0.13, 0.13, 0.18);
    cairo_rectangle(cr, 0, 0, gate * w, h);
    cairo_fill(cr);
  }
  if (open) cairo_set_source_rgb(cr, 0.16, 0.62, 0.16);
  else cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.45);
  cairo_rectangle(cr, 0, 0, self->quality_ * w, h);
  cairo_fill(cr);
  if (gate > 0) {
    double x = std::round(gate * w) - 1;
    cairo_set_source_rgb(cr, 0.82, 0.13, 0.13);
    cairo_rectangle(cr, x, 0, 2, h);
    cairo_fill(cr);
  }
}

void MainWindow::updateQualityTooltip() {
  char buf[160];
  if (settings_.squelch <= 0)
    snprintf(buf, sizeof buf, "Decoder signal quality %.2f (squelch off)", quality_);
  else
    snprintf(buf, sizeof buf, "Decoder signal quality %.2f, squelch gate %.2f (red line): %s", quality_,
             settings_.squelch, squelched_ ? "muted" : "passing");
  setTooltipIfChanged(qualityBar_, buf);
}

GtkWidget* MainWindow::buildRxPanes() {
  GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  size_t engines = rx_.bank().size();
  size_t n = engines + 2;   // + the merged best-guess slot and the radio's own decoder
  rxViews_.resize(n); rxBufs_.resize(n); rxEndMarks_.resize(n); rxWord_.resize(n);
  callTags_.resize(n); scpTags_.resize(n); echoTags_.resize(n); timeTags_.resize(n);
  myCallTags_.resize(n); cqTags_.resize(n); reportTags_.resize(n); exchangeTags_.resize(n);
  rxHighlight_.assign(n, RxHighlighter{});
  rxLineStart_.assign(n, true);
  echoStarted_.assign(n, false);
  rxBreaks_.assign(n, LineBreaks{});
  rxPanes_.assign(n, nullptr);
  modeDrops_.assign(engines, nullptr);
  // Layout: the engine panes side by side (the way contesters run MMTTY and 2Tone
  // next to each other), the best-guess pane full width under them; Preferences can
  // put it above them instead (applyDecoderSettings sets the order).
  GtkWidget* engineRow = engineRow_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_set_homogeneous(GTK_BOX(engineRow), TRUE);
  gtk_widget_set_vexpand(engineRow, TRUE);
  std::vector<size_t> order{static_cast<size_t>(rx_.voteSlot())};
  for (size_t i = 0; i < engines; ++i) order.push_back(i);
  order.push_back(static_cast<size_t>(radioSlot()));
  for (size_t i : order) {
    bool isVotePane = i == static_cast<size_t>(rx_.voteSlot());
    GtkWidget* pane = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(pane, TRUE);
    gtk_widget_set_hexpand(pane, TRUE);
    rxPanes_[i] = pane;
    if (isVotePane) { gtk_box_append(GTK_BOX(box), pane); gtk_box_append(GTK_BOX(box), engineRow); }
    else gtk_box_append(GTK_BOX(engineRow), pane);
    GtkWidget* head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    bool isVote = i == static_cast<size_t>(rx_.voteSlot());
    bool isRadio = i == static_cast<size_t>(radioSlot());
    std::string title = isVote ? "Best guess (vote of the engines)" : isRadio ? "Radio (its built-in decoder)" : rx_.bank().slot(i).label;
    GtkWidget* label = gtk_label_new(title.c_str());
    if (isVote) voteTitle_ = label;
    gtk_widget_add_css_class(label, "caption");
    gtk_widget_add_css_class(label, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(label), 0.f);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_box_append(GTK_BOX(head), label);
    if (!isVote && !isRadio && i < 2) {
      static const char* modes[] = {"Normal", "Selective", "Flutter", "Custom", nullptr};
      GtkWidget* drop = gtk_drop_down_new_from_strings(modes);
      gtk_widget_add_css_class(drop, "flat");
      gtk_widget_set_tooltip_text(drop, "Decoder behavior: Normal, Selective (narrow, for crowded bands), Flutter (wide, fast ATC), or the Custom values from Preferences → Decoders");
      g_object_set_data(G_OBJECT(drop), "slot", GINT_TO_POINTER(static_cast<int>(i)));
      g_signal_connect(drop, "notify::selected", G_CALLBACK(onModeNotify), this);
      gtk_box_append(GTK_BOX(head), drop);
      modeDrops_[i] = drop;
    }
    gtk_box_append(GTK_BOX(pane), head);

    GtkWidget* view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(view), 6);
    gtk_widget_add_css_class(view, "rx-view");
    GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    rxEndMarks_[i] = gtk_text_buffer_create_mark(buf, nullptr, &end, FALSE);
    callTags_[i] = gtk_text_buffer_create_tag(buf, nullptr, "foreground", "#2a7fff", "weight", PANGO_WEIGHT_BOLD, nullptr);
    scpTags_[i] = gtk_text_buffer_create_tag(buf, nullptr, "foreground", "#1a9c3c", "weight", PANGO_WEIGHT_BOLD, "underline", PANGO_UNDERLINE_SINGLE, nullptr);
    // The operator's own call has to catch the eye in a screen full of calls: a marker-pen background.
    myCallTags_[i] = gtk_text_buffer_create_tag(buf, nullptr, "foreground", "#1a1a1a", "background", "#ffd84a", "weight", PANGO_WEIGHT_BOLD, nullptr);
    cqTags_[i] = gtk_text_buffer_create_tag(buf, nullptr, "foreground", "#9141ac", "weight", PANGO_WEIGHT_BOLD, nullptr);
    reportTags_[i] = gtk_text_buffer_create_tag(buf, nullptr, "foreground", "#c64600", nullptr);
    exchangeTags_[i] = gtk_text_buffer_create_tag(buf, nullptr, "foreground", "#c64600", "weight", PANGO_WEIGHT_BOLD, nullptr);
    echoTags_[i] = gtk_text_buffer_create_tag(buf, nullptr, "foreground", "#d03030", nullptr);
    timeTags_[i] = gtk_text_buffer_create_tag(buf, nullptr, "foreground", "#8a8a8a", "scale", 0.85, nullptr);
    rxViews_[i] = view; rxBufs_[i] = buf;
    keepSelectionOnAppend(buf);

    GtkGesture* click = gtk_gesture_click_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(click), GTK_PHASE_CAPTURE);
    g_signal_connect(click, "pressed", G_CALLBACK(onRxClicked), this);
    gtk_widget_add_controller(view, GTK_EVENT_CONTROLLER(click));
    GtkGesture* rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(rclick), GTK_PHASE_CAPTURE);
    g_signal_connect(rclick, "pressed", G_CALLBACK(onRxRightClickEnter), this);
    gtk_widget_add_controller(view, GTK_EVENT_CONTROLLER(rclick));

    // A word left in the wrong Baudot shift ("QWY" for 126): hovering shows the other
    // reading, the context menu rewrites it. The tooltip is asked for by GTK when the
    // pointer rests, never set from the poll loop (that would stop every tooltip).
    gtk_widget_set_has_tooltip(view, TRUE);
    g_signal_connect(view, "query-tooltip", G_CALLBACK(onRxQueryTooltip), this);
    GtkGesture* menuClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(menuClick), GDK_BUTTON_SECONDARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(menuClick), GTK_PHASE_CAPTURE);
    g_signal_connect(menuClick, "pressed", G_CALLBACK(onRxSecondaryPressed), this);
    gtk_widget_add_controller(view, GTK_EVENT_CONTROLLER(menuClick));

    GtkWidget* scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(pane), scroll);
  }
  return box;
}

GtkWidget* MainWindow::buildTxPane() {
  GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget* label = gtk_label_new("Transmit (type ahead; Ctrl+T TX, Ctrl+R RX, Esc abort)");
  gtk_widget_add_css_class(label, "caption");
  gtk_widget_add_css_class(label, "dim-label");
  gtk_label_set_xalign(GTK_LABEL(label), 0.f);
  gtk_box_append(GTK_BOX(box), label);
  txView_ = gtk_text_view_new();
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(txView_), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_monospace(GTK_TEXT_VIEW(txView_), TRUE);
  gtk_text_view_set_left_margin(GTK_TEXT_VIEW(txView_), 6);
  gtk_widget_add_css_class(txView_, "tx-view");
  txBuf_ = gtk_text_view_get_buffer(GTK_TEXT_VIEW(txView_));
  GtkTextIter it;
  gtk_text_buffer_get_start_iter(txBuf_, &it);
  txSentMark_ = gtk_text_buffer_create_mark(txBuf_, nullptr, &it, TRUE);
  txSentTag_ = gtk_text_buffer_create_tag(txBuf_, nullptr, "foreground", "#888888", nullptr);
  g_signal_connect(txBuf_, "changed", G_CALLBACK(onTxBufferChanged), this);
  GtkWidget* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), txView_);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_size_request(scroll, -1, 90);
  gtk_widget_set_vexpand(scroll, TRUE);
  gtk_box_append(GTK_BOX(box), scroll);
  return box;
}

GtkWidget* MainWindow::buildMacroBar() {
  GtkWidget* grid = gtk_grid_new();
  gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
  gtk_grid_set_column_spacing(GTK_GRID(grid), 3);
  gtk_grid_set_row_spacing(GTK_GRID(grid), 3);
  macroButtons_.resize(activeMacros().size());
  for (size_t i = 0; i < activeMacros().size(); ++i) {
    GtkWidget* b = gtk_button_new();
    g_object_set_data(G_OBJECT(b), "macro-index", GINT_TO_POINTER(static_cast<int>(i)));
    g_signal_connect(b, "clicked", G_CALLBACK(onMacroClicked), this);
    GtkGesture* rc = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rc), GDK_BUTTON_SECONDARY);
    g_signal_connect(rc, "pressed", G_CALLBACK(onMacroRightClick), this);
    gtk_widget_add_controller(b, GTK_EVENT_CONTROLLER(rc));
    gtk_grid_attach(GTK_GRID(grid), b, static_cast<int>(i % 6), static_cast<int>(i / 6), 1, 1);
    macroButtons_[i] = b;
  }
  return grid;
}

GtkWidget* MainWindow::buildBandBar() {
  GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
  GtkWidget* lbl = gtk_label_new("Band");
  gtk_widget_add_css_class(lbl, "dim-label");
  gtk_box_append(GTK_BOX(row), lbl);
  bandButtons_.clear();
  for (size_t i = 0; i < settings_.bands.size(); ++i) {
    GtkWidget* b = gtk_button_new_with_label(settings_.bands[i].label.c_str());
    gtk_widget_add_css_class(b, "band-button");
    gtk_widget_set_hexpand(b, TRUE);
    g_object_set_data(G_OBJECT(b), "band-index", GINT_TO_POINTER(static_cast<int>(i)));
    g_signal_connect(b, "clicked", G_CALLBACK(onBandClicked), this);
    gtk_box_append(GTK_BOX(row), b);
    bandButtons_.push_back(b);
  }
  return row;
}

void MainWindow::onBandClicked(GtkButton* b, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "band-index"));
  if (idx < 0 || idx >= static_cast<int>(self->settings_.bands.size())) return;
  // Return to where the dial last was on that band. A click on the band you
  // are already on goes to the preset, so the segment center is one more click away.
  // RTTY, PSK and Olivia each have their own preset and their own memory: they are not in the same place.
  const BandPreset& band = self->settings_.bands[idx];
  const double last = band.lastFor(self->settings_.rxMode);
  const double preset = band.presetFor(self->settings_.rxMode);
  bool onThisBand = bandForFrequency(self->dialFreqHz()) == band.label;
  bool remembered = last > 0 && bandForFrequency(last) == band.label;
  self->setDial(!onThisBand && remembered ? last : preset);
}

void MainWindow::setDial(double hz) {
  if (rig_.isOpen()) {
    queueQsy(hz);
  } else {
    settings_.manualDialHz = hz;
    updateFreqDisplay(rigState_);
  }
  rx_.resetAfc();
  updateDupe();
}

// gtk_widget_set_tooltip_text() on a mapped widget restarts GTK's tooltip hover
// timer for the whole display, so a call made on every rig poll (this runs from
// updateFreqDisplay) meant no tooltip anywhere could ever appear. Only touch the
// property when the text really changes.
void MainWindow::setTooltipIfChanged(GtkWidget* w, const char* text) {
  const char* cur = gtk_widget_get_tooltip_text(w);
  if (cur && text && std::strcmp(cur, text) == 0) return;
  if (!cur && (!text || !*text)) return;
  gtk_widget_set_tooltip_text(w, text && *text ? text : nullptr);
}

void MainWindow::updateBandHighlight() {
  std::string band = bandForFrequency(dialFreqHz());
  if (band != bandMapBand_) { bandMapBand_ = band; bandMapDirty_ = true; }
  for (size_t i = 0; i < bandButtons_.size() && i < settings_.bands.size(); ++i) {
    bool on = !band.empty() && settings_.bands[i].label == band;
    if (on) settings_.bands[i].lastFor(settings_.rxMode) = dialFreqHz();   // per-band, per-mode memory for the band buttons
    if (on) gtk_widget_add_css_class(bandButtons_[i], "band-active");
    else gtk_widget_remove_css_class(bandButtons_[i], "band-active");
    char tip[48];
    snprintf(tip, sizeof tip, "%.1f kHz", settings_.bands[i].presetFor(settings_.rxMode) / 1000.0);
    setTooltipIfChanged(bandButtons_[i], tip);
  }
}

GtkWidget* MainWindow::buildLogRow() {
  GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  auto entry = [&](const char* placeholder, int chars, GtkWidget** out) {
    GtkWidget* e = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(e), placeholder);
    gtk_editable_set_width_chars(GTK_EDITABLE(e), chars);
    gtk_box_append(GTK_BOX(row), e);
    *out = e;
  };
  entry("Call", 10, &callEntry_);
  gtk_widget_add_css_class(callEntry_, "call-entry");
  g_signal_connect(callEntry_, "changed", G_CALLBACK(onCallChanged), this);
  entry("RST S", 5, &rstSEntry_);
  gtk_editable_set_text(GTK_EDITABLE(rstSEntry_), "599");
  entry("RST R", 5, &rstREntry_);
  gtk_editable_set_text(GTK_EDITABLE(rstREntry_), "599");
  entry("Exch rcvd", 10, &exchEntry_);
  entry("Name", 10, &nameEntry_);
  GtkWidget* serialLabel = gtk_label_new("Serial");
  gtk_widget_add_css_class(serialLabel, "dim-label");
  gtk_box_append(GTK_BOX(row), serialLabel);
  serialSpin_ = gtk_spin_button_new_with_range(1, 9999, 1);
  gtk_spin_button_set_value(GTK_SPIN_BUTTON(serialSpin_), 1);
  gtk_box_append(GTK_BOX(row), serialSpin_);
  dupeLabel_ = gtk_label_new("");
  gtk_widget_add_css_class(dupeLabel_, "dupe-label");
  gtk_box_append(GTK_BOX(row), dupeLabel_);
  callInfoLabel_ = gtk_label_new("");   // worked-before / callbook details for the Call field
  gtk_widget_add_css_class(callInfoLabel_, "dim-label");
  gtk_widget_add_css_class(callInfoLabel_, "caption");
  gtk_label_set_xalign(GTK_LABEL(callInfoLabel_), 0.f);
  gtk_label_set_ellipsize(GTK_LABEL(callInfoLabel_), PANGO_ELLIPSIZE_END);
  gtk_widget_set_hexpand(callInfoLabel_, TRUE);
  gtk_box_append(GTK_BOX(row), callInfoLabel_);
  qsoCountLabel_ = gtk_label_new("");
  gtk_widget_add_css_class(qsoCountLabel_, "dim-label");
  gtk_box_append(GTK_BOX(row), qsoCountLabel_);
  GtkWidget* logBtn = gtk_button_new_with_label("Log QSO");
  gtk_actionable_set_action_name(GTK_ACTIONABLE(logBtn), "win.log-qso");
  gtk_widget_add_css_class(logBtn, "suggested-action");
  gtk_box_append(GTK_BOX(row), logBtn);
  GtkWidget* clrBtn = gtk_button_new_with_label("Clear");
  gtk_actionable_set_action_name(GTK_ACTIONABLE(clrBtn), "win.clear-qso");
  gtk_box_append(GTK_BOX(row), clrBtn);
  GtkWidget* bookBtn = gtk_button_new_with_label("Logbook");
  gtk_actionable_set_action_name(GTK_ACTIONABLE(bookBtn), "win.logbook");
  gtk_widget_set_tooltip_text(bookBtn, "Open the logbook window: search, correct or delete QSOs, and open or start another logbook file");
  gtk_box_append(GTK_BOX(row), bookBtn);
  return row;
}

GtkWidget* MainWindow::buildControlRow() {
  // The controls come in three groups that wrap onto further lines when the window is
  // narrower than all of them side by side, so the row never sets the window's width.
  GtkWidget* flow = gtk_flow_box_new();
  gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
  gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 1);
  gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 3);
  gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 8);
  gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 2);
  gtk_widget_add_css_class(flow, "control-row");
  GtkWidget* row = nullptr;
  auto group = [&] {
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(row, GTK_ALIGN_START);
    gtk_flow_box_append(GTK_FLOW_BOX(flow), row);
    gtk_widget_set_focusable(gtk_widget_get_parent(row), FALSE);   // the GtkFlowBoxChild: keep Tab on the controls
  };
  group();
  txButton_ = gtk_toggle_button_new_with_label("TX");
  gtk_widget_add_css_class(txButton_, "tx-button");
  gtk_widget_set_size_request(txButton_, 90, -1);
  g_signal_connect(txButton_, "toggled", G_CALLBACK(onTxToggled), this);
  gtk_box_append(GTK_BOX(row), txButton_);
  tuneButton_ = gtk_toggle_button_new_with_label("Tune");
  gtk_widget_add_css_class(tuneButton_, "tune-button");
  gtk_widget_set_tooltip_text(tuneButton_, "Key the transmitter with a steady mark tone to set drive and ALC; switches off after the time-out set in Preferences → Transmit");
  g_signal_connect(tuneButton_, "toggled", G_CALLBACK(onTuneToggled), this);
  gtk_box_append(GTK_BOX(row), tuneButton_);
  GtkWidget* abortBtn = gtk_button_new_with_label("Abort");
  gtk_actionable_set_action_name(GTK_ACTIONABLE(abortBtn), "win.abort-tx");
  gtk_widget_add_css_class(abortBtn, "destructive-action");
  gtk_box_append(GTK_BOX(row), abortBtn);
  GtkWidget* clearTextBtn = gtk_button_new_with_label("Clear text");
  gtk_actionable_set_action_name(GTK_ACTIONABLE(clearTextBtn), "win.clear-text");
  gtk_widget_set_tooltip_text(clearTextBtn, "Clear the receive and transmit text areas (Ctrl+K)");
  gtk_box_append(GTK_BOX(row), clearTextBtn);

  group();
  gtk_box_append(GTK_BOX(row), gtk_label_new("Mode"));
  {
    const char* names[kModemCount + 1] = {};
    for (size_t i = 0; i < kModemCount; ++i) names[i] = kModemTable[i].name;
    modemDrop_ = gtk_drop_down_new_from_strings(names);
  }
  gtk_widget_set_tooltip_text(modemDrop_, "RTTY, PSK31 and PSK63 (BPSK or QPSK), Olivia or Contestia by tones / bandwidth. The band buttons, the macros, the log and the rig mode on TX follow it");
  g_signal_connect(modemDrop_, "notify::selected", G_CALLBACK(onModemNotify), this);
  gtk_box_append(GTK_BOX(row), modemDrop_);
  {
    static const char* zooms[] = {"1×", "2×", "4×", "8×", nullptr};
    zoomDrop_ = gtk_drop_down_new_from_strings(zooms);
    gtk_widget_set_tooltip_text(zoomDrop_, "Waterfall zoom: that fraction of the range, around the signal tuned in (Ctrl + scroll wheel on the waterfall)");
    g_signal_connect(zoomDrop_, "notify::selected", G_CALLBACK(+[](GObject* d, GParamSpec*, gpointer p) {
      auto* self = static_cast<MainWindow*>(p);
      if (self->suppressControlEvents_) return;
      self->setWaterfallZoom(1 << gtk_drop_down_get_selected(GTK_DROP_DOWN(d)));
    }), this);
    GtkWidget* zoomBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(zoomBox), gtk_label_new("Zoom"));
    gtk_box_append(GTK_BOX(zoomBox), zoomDrop_);
    gtk_box_append(GTK_BOX(row), zoomBox);
  }
  // The RTTY-only controls share a box, so PSK and Olivia can put them away together.
  rttyControls_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_box_append(GTK_BOX(row), rttyControls_);
  row = rttyControls_;
  gtk_box_append(GTK_BOX(row), gtk_label_new("Baud"));
  baudDrop_ = gtk_drop_down_new_from_strings(kBauds);
  g_signal_connect(baudDrop_, "notify::selected", G_CALLBACK(onControlNotify), this);
  gtk_box_append(GTK_BOX(row), baudDrop_);
  gtk_box_append(GTK_BOX(row), gtk_label_new("Shift"));
  shiftDrop_ = gtk_drop_down_new_from_strings(kShifts);
  g_signal_connect(shiftDrop_, "notify::selected", G_CALLBACK(onControlNotify), this);
  gtk_box_append(GTK_BOX(row), shiftDrop_);
  gtk_box_append(GTK_BOX(row), gtk_label_new("Tones"));
  {
    std::vector<const char*> names;
    for (const auto& tp : tonePresets()) names.push_back(tp.name);
    names.push_back(nullptr);
    tonesDrop_ = gtk_drop_down_new_from_strings(names.data());
    gtk_widget_set_tooltip_text(tonesDrop_, "Mark / space tone preset (edit freely in Preferences → RTTY)");
    g_signal_connect(tonesDrop_, "notify::selected", G_CALLBACK(onTonesNotify), this);
    gtk_box_append(GTK_BOX(row), tonesDrop_);
  }

  group();
  auto check = [&](const char* label, const char* tip) {
    GtkWidget* c = gtk_check_button_new_with_label(label);
    gtk_widget_set_tooltip_text(c, tip);
    g_signal_connect(c, "toggled", G_CALLBACK(onControlChanged), this);
    gtk_box_append(GTK_BOX(row), c);
    return c;
  };
  afcCheck_ = check("AFC", "Automatic frequency control");
  atcCheck_ = check("ATC", "Automatic threshold control");
  revCheck_ = check("Rev", "Exchange mark and space, for a station that sends reversed; the tone pair stays where it is. "
                           "Unticked (default): space above mark, 2125 / 2295, as heard on the lower sideband; "
                           "with the rig in USB the two are swapped automatically (Preferences → RTTY)");
  netCheck_ = check("Net", "Transmit on the AFC-tracked receive tones");
  lockCheck_ = check("Lock", "Keep RTTY tones fixed: left-click, scroll wheel and Skimmer clicks QSY the rig instead of moving the audio tone window");
  autoRxCheck_ = check("Auto RX", "Return to receive automatically after the TX buffer empties (delay in Preferences)");
  autoCqCheck_ = gtk_check_button_new_with_label("Auto CQ");
  gtk_widget_set_tooltip_text(autoCqCheck_, "Repeat the CQ macro with a pause between calls; stops when a callsign is entered or TX is aborted");
  g_signal_connect(autoCqCheck_, "toggled", G_CALLBACK(+[](GtkCheckButton* b, gpointer p) {
    auto* self = static_cast<MainWindow*>(p);
    if (self->suppressControlEvents_) return;
    self->setAutoCq(gtk_check_button_get_active(b));
  }), this);
  gtk_box_append(GTK_BOX(row), autoCqCheck_);
  return flow;
}

GtkWidget* MainWindow::buildStatusBar() {
  statusLabel_ = gtk_label_new("");
  gtk_widget_add_css_class(statusLabel_, "caption");
  gtk_widget_add_css_class(statusLabel_, "dim-label");
  gtk_label_set_xalign(GTK_LABEL(statusLabel_), 0.f);
  gtk_label_set_ellipsize(GTK_LABEL(statusLabel_), PANGO_ELLIPSIZE_END);
  gtk_label_set_single_line_mode(GTK_LABEL(statusLabel_), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(statusLabel_), 60);
  gtk_widget_set_hexpand(statusLabel_, TRUE);
  // The version at the right end, so a screenshot or a report says which build it is
  // (issue #101): the tag, or the tag and the commit for a build made between tags.
  // "v0.6.0" as the tag is written; a build that saw no tag has only the commit, with no "v".
  std::string v = gtty::version();
  if (!v.empty() && g_ascii_isdigit(v[0]) && v.find('.') != std::string::npos) v = "v" + v;
  GtkWidget* version = gtk_label_new(v.c_str());
  gtk_widget_add_css_class(version, "caption");
  gtk_widget_add_css_class(version, "dim-label");
  gtk_widget_add_css_class(version, "numeric");
  gtk_label_set_selectable(GTK_LABEL(version), TRUE);
  gtk_widget_set_can_focus(version, FALSE);
  gtk_widget_set_tooltip_text(version, "The version of gtty that is running");
  GtkWidget* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
  gtk_box_append(GTK_BOX(bar), statusLabel_);
  gtk_box_append(GTK_BOX(bar), version);
  return bar;
}

void MainWindow::installActions() {
  g_action_map_add_action(G_ACTION_MAP(window_), scope_.detachAction());
  struct A { const char* name; };
  static const char* names[] = {"prefs", "reset-afc", "clear-rx", "logbook", "export-adif", "export-cabrillo", "upload-log", "about",
                                "log-qso", "clear-qso", "abort-tx", "start-tx", "stop-tx", "clear-notches",
                                "clear-text", "profile-clone", "profile-rename", "profile-delete",
                                "profile-reset", "cw-id", "help", "other-shift", "close", "zero-beat", nullptr};
  for (int i = 0; names[i]; ++i) {
    GSimpleAction* a = g_simple_action_new(names[i], nullptr);
    g_signal_connect(a, "activate", G_CALLBACK(onAction), this);
    g_action_map_add_action(G_ACTION_MAP(window_), G_ACTION(a));
  }
  // Radio-style action whose state is the active configuration profile.
  profileAction_ = g_simple_action_new_stateful("profile", G_VARIANT_TYPE_STRING,
                                                g_variant_new_string(settings_.profile.c_str()));
  g_signal_connect(profileAction_, "activate", G_CALLBACK(onProfileSelected), this);
  g_action_map_add_action(G_ACTION_MAP(window_), G_ACTION(profileAction_));
  skimmerAction_ = g_simple_action_new_stateful("skimmer", nullptr, g_variant_new_boolean(settings_.skimmerEnabled));
  g_signal_connect(skimmerAction_, "activate", G_CALLBACK(onSkimmerToggled), this);
  g_action_map_add_action(G_ACTION_MAP(window_), G_ACTION(skimmerAction_));
  bandMapAction_ = g_simple_action_new_stateful("bandmap", nullptr, g_variant_new_boolean(settings_.bandMapVisible));
  g_signal_connect(bandMapAction_, "activate", G_CALLBACK(onBandMapToggled), this);
  g_action_map_add_action(G_ACTION_MAP(window_), G_ACTION(bandMapAction_));
  modemOnlyAction_ = g_simple_action_new_stateful("modem-only", nullptr, g_variant_new_boolean(settings_.modemOnly));
  g_signal_connect(modemOnlyAction_, "activate", G_CALLBACK(onModemOnlyToggled), this);
  g_action_map_add_action(G_ACTION_MAP(window_), G_ACTION(modemOnlyAction_));
  GtkApplication* app = gtk_window_get_application(GTK_WINDOW(window_));
  const char* prefsAccels[] = {"<Control>comma", nullptr};
  gtk_application_set_accels_for_action(app, "win.prefs", prefsAccels);
  const char* txAccels[] = {"<Control>t", nullptr};
  gtk_application_set_accels_for_action(app, "win.start-tx", txAccels);
  const char* rxAccels[] = {"<Control>r", nullptr};
  gtk_application_set_accels_for_action(app, "win.stop-tx", rxAccels);
  const char* abortAccels[] = {"Escape", nullptr};
  gtk_application_set_accels_for_action(app, "win.abort-tx", abortAccels);
  const char* logAccels[] = {"<Control>l", nullptr};
  gtk_application_set_accels_for_action(app, "win.log-qso", logAccels);
  const char* modemOnlyAccels[] = {"<Control>m", nullptr};
  gtk_application_set_accels_for_action(app, "win.modem-only", modemOnlyAccels);
  const char* clearTextAccels[] = {"<Control>k", nullptr};
  gtk_application_set_accels_for_action(app, "win.clear-text", clearTextAccels);
  const char* zeroBeatAccels[] = {"<Control>b", nullptr};
  gtk_application_set_accels_for_action(app, "win.zero-beat", zeroBeatAccels);
  // Plain F1 runs a macro, so Help takes Ctrl+F1.
  const char* helpAccels[] = {"<Control>F1", nullptr};
  gtk_application_set_accels_for_action(app, "win.help", helpAccels);
  // Alt+F4 is usually the window manager's, but not every desktop binds it.
  const char* closeAccels[] = {"<Control>q", "<Control>w", "<Alt>F4", nullptr};
  gtk_application_set_accels_for_action(app, "win.close", closeAccels);
}

void MainWindow::installShortcuts() {
  GtkEventController* sc = gtk_shortcut_controller_new();
  gtk_shortcut_controller_set_scope(GTK_SHORTCUT_CONTROLLER(sc), GTK_SHORTCUT_SCOPE_GLOBAL);
  for (int i = 0; i < 12 && i < static_cast<int>(activeMacros().size()); ++i) {
    char key[8];
    snprintf(key, sizeof key, "F%d", i + 1);
    GtkShortcut* s = gtk_shortcut_new_with_arguments(gtk_shortcut_trigger_parse_string(key),
                                                     gtk_callback_action_new(onShortcut, this, nullptr),
                                                     "i", i);
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(sc), s);
  }
  gtk_widget_add_controller(window_, sc);
}

void MainWindow::applyTheme() {
  AdwColorScheme scheme = settings_.theme == 1 ? ADW_COLOR_SCHEME_FORCE_LIGHT
                        : settings_.theme == 2 ? ADW_COLOR_SCHEME_FORCE_DARK
                                               : ADW_COLOR_SCHEME_DEFAULT;
  adw_style_manager_set_color_scheme(adw_style_manager_get_default(), scheme);
}

void MainWindow::applyCss() {
  char css[2048];
  snprintf(css, sizeof css,
           ".freq-display { font-family: monospace; font-size: 22px; font-weight: bold; }"
           ".ptt-rx { color: #2a9d2a; font-weight: bold; }"
           ".ptt-tx { color: #d02020; font-weight: bold; }"
           ".rx-view, .tx-view { font-size: %dpx; }"
           ".tx-view { background: alpha(#ffcc00, 0.10); }"
           ".tx-button:checked { background: #d02020; color: white; }"
           ".dupe-label { color: #d02020; font-weight: bold; }"
           ".call-entry { font-weight: bold; text-transform: uppercase; }"
           ".band-button { padding: 2px 4px; min-width: 36px; }"
           ".control-row > flowboxchild { padding: 0; }"
           ".band-active { background: @accent_bg_color; color: @accent_fg_color; font-weight: bold; }"
           ".tune-button:checked { background: #e0a000; color: black; }"
           ".spot-freq { font-family: monospace; }"
           ".spot-call { font-weight: bold; }"
           ".spot-dupe { opacity: 0.45; }"
           ".spot-new .spot-call { color: @accent_color; }",
           settings_.fontSize);
  GtkCssProvider* p = gtk_css_provider_new();
  gtk_css_provider_load_from_string(p, css);
  gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(p),
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref(p);
}

}  // namespace gtty
