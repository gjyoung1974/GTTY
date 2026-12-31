// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// MainWindow: transmit, macros, Tune, CW ID and the rig filter controls.
#include "main_window_impl.h"

namespace gtty {

// ----------------------------------------------------------------------- TX

void MainWindow::startTx() {
  if (tx_.transmitting() && !tx_.stopping()) return;
  if (cwKeyer() && !tx_.transmitting()) {
    if (cwViaRig() && !rigState_.connected) { toast("CW through the rig's keyer needs the rig connected (Preferences → Rig); without one, send an audio tone (Preferences → Transmit → CW)"); return; }
    if (rigModeWrongForKeyer() && !keyerModeWarned_) {
      keyerModeWarned_ = true;   // once: the header keeps saying it
      toast("A keyer keys the rig in CW: set CW on the rig or as the rig mode on TX, or send an audio tone (Preferences → Transmit → CW)");
    }
  }
  if (sendsAudio() && !tx_.transmitting()) {
    // PSK, Olivia and the CW tone are audio whatever RTTY is keyed with: without an output device nothing goes out.
    if (!engine_.outputOpen()) { toast(std::string(modeName()) + " needs an audio output device (Preferences → Audio)"); return; }
    if (rigModeWrongForPsk())
      toast("The rig is in " + rigState_.mode + ", which takes no audio: set a sideband or data mode, or a rig mode on TX for " + (cw() ? "CW" : "PSK and Olivia") + " in Preferences → Transmit");
    else warnKeyingOnce();
    tx_.setAudioReverse(audioLowerSideband(true));
  }
  if (rigModeWrongForAfsk() && !tx_.transmitting() && !afskModeWarned_) {
    afskModeWarned_ = true;   // once: some rigs do take audio in RTTY, and the header keeps saying it
    toast("AFSK with the rig in RTTY: most rigs take no audio in that mode. If no power comes out, set Rig mode on TX to PKTLSB or PKTUSB (Preferences → Transmit)");
  }
  RttyParams p = activeRtty();
  if (settings_.netTx) p.markFreq += primaryAfc_;
  tx_.setParams(p);
  tx_.setPskCarrier(carrierHz() + (settings_.netTx ? primaryAfc_ : 0.0));
  txSentAny_ = false;
  txEmptySince_ = 0;
  tx_.startTx();
  sendPendingTxText();
  gtk_widget_grab_focus(txView_);
}

void MainWindow::stopTx() {
  rxWhenTxEmpty_ = false;
  if (!tx_.transmitting()) return;
  sendPendingTxText(true);
  tx_.stopTx();
}

// fldigi's main.rx, as a logger uses it to stop a message (TLF: Escape, or a
// new message while one is going out): finish the character on the air, drop
// the rest, and leave unsent text in the TX pane for the logger to clear.
void MainWindow::stopTxNow() {
  rxWhenTxEmpty_ = false;
  setAutoCq(false);
  if (!tx_.transmitting()) return;
  tx_.cancelPending();
  tx_.stopTx();
}

void MainWindow::abortTx() {
  setAutoCq(false);
  rxWhenTxEmpty_ = false;
  tx_.abortTx();
  clearTxBuffer();
}

void MainWindow::sendPendingTxText(bool flushAll) {
  if (!tx_.transmitting() || tx_.stopping()) return;
  GtkTextIter a, b;
  gtk_text_buffer_get_iter_at_mark(txBuf_, &a, txSentMark_);
  gtk_text_buffer_get_end_iter(txBuf_, &b);
  if (gtk_text_iter_equal(&a, &b)) return;
  gchar* text = gtk_text_buffer_get_text(txBuf_, &a, &b, FALSE);
  std::string pending = text;
  g_free(text);
  if (settings_.txWordMode && !flushAll) {
    // Send only through the last word boundary so the current word can still be edited.
    size_t cut = pending.find_last_of(" \n");
    if (cut == std::string::npos) return;
    pending.resize(cut + 1);
    b = a;
    gtk_text_iter_forward_chars(&b, static_cast<int>(g_utf8_strlen(pending.c_str(), -1)));
  }
  tx_.sendText(pending);
  gtk_text_buffer_apply_tag(txBuf_, txSentTag_, &a, &b);
  gtk_text_buffer_move_mark(txBuf_, txSentMark_, &b);
}

void MainWindow::insertTxText(const std::string& text) {
  GtkTextIter end;
  gtk_text_buffer_get_end_iter(txBuf_, &end);
  gtk_text_buffer_insert(txBuf_, &end, text.c_str(), -1);
}

// Text queued by a logger over XML-RPC. fldigi's "^r" is taken out and acted on:
// back to receive when the text has been sent (see poll()).
void MainWindow::insertLoggerTxText(const std::string& text) {
  TxControlText t = extractTxControls(text);
  // A logger's Backspace (0x08, e.g. TLF while typing) erases the last character
  // of the TX pane if it has not gone out yet. Once sent it cannot be taken back:
  // ITA2 has no backspace code, so the BS is dropped.
  size_t start = 0;
  for (size_t bs; (bs = t.text.find('\b', start)) != std::string::npos; start = bs + 1) {
    if (bs > start) insertTxText(t.text.substr(start, bs - start));
    GtkTextIter sent, end;
    gtk_text_buffer_get_iter_at_mark(txBuf_, &sent, txSentMark_);
    gtk_text_buffer_get_end_iter(txBuf_, &end);
    if (gtk_text_iter_compare(&end, &sent) <= 0) continue;
    GtkTextIter prev = end;
    gtk_text_iter_backward_char(&prev);
    gtk_text_buffer_delete(txBuf_, &prev, &end);
  }
  t.text.erase(0, start);
  if (!t.text.empty()) insertTxText(t.text);
  if (t.returnToRx && (tx_.transmitting() || !unsentTxText().empty())) rxWhenTxEmpty_ = true;
}

void MainWindow::onTxBufferChanged(GtkTextBuffer*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  self->sendPendingTxText();
}

void MainWindow::onTxToggled(GtkToggleButton* b, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  if (gtk_toggle_button_get_active(b)) self->startTx(); else self->stopTx();
}

void MainWindow::runMacro(int idx) {
  if (idx < 0 || idx >= static_cast<int>(activeMacros().size())) return;
  ctx_.call = upper(gtk_editable_get_text(GTK_EDITABLE(callEntry_)));
  ctx_.rstSent = gtk_editable_get_text(GTK_EDITABLE(rstSEntry_));
  ctx_.rstRcvd = gtk_editable_get_text(GTK_EDITABLE(rstREntry_));
  ctx_.exchRcvd = gtk_editable_get_text(GTK_EDITABLE(exchEntry_));
  ctx_.name = gtk_editable_get_text(GTK_EDITABLE(nameEntry_));
  ctx_.serial = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(serialSpin_));
  ctx_.freqHz = dialFreqHz();
  ctx_.band = bandForFrequency(ctx_.freqHz);
  ctx_.mode = modeName();
  // In a contest <XCHG> is its exchange; outside one it is what a logger set, if any.
  if (!settings_.contestId.empty()) ctx_.exchSent = sentExchange(ctx_.serial);
  // An exchange macro without an exchange would send the report and nothing after it.
  if (ctx_.exchSent.empty()) {
    std::string tags = upper(activeMacros()[idx].text);
    if (tags.find("<XCHG>") != std::string::npos || tags.find("<XOUT>") != std::string::npos)
      toast("No exchange to send: choose the contest and its exchange in Preferences → Contest");
  }
  for (const auto& a : expandMacro(activeMacros()[idx].text, ctx_)) {
    switch (a.type) {
      case MacroAction::Type::Text: insertTxText(a.text); break;
      case MacroAction::Type::Tx: startTx(); break;
      case MacroAction::Type::Rx: stopTx(); break;
      case MacroAction::Type::Log: logQso(); break;
      case MacroAction::Type::ClearRx: clearRx(); break;
      case MacroAction::Type::ClearTx: abortTx(); break;
      case MacroAction::Type::IncSerial: gtk_spin_button_spin(GTK_SPIN_BUTTON(serialSpin_), GTK_SPIN_STEP_FORWARD, 1); break;
      case MacroAction::Type::DecSerial: gtk_spin_button_spin(GTK_SPIN_BUTTON(serialSpin_), GTK_SPIN_STEP_BACKWARD, 1); break;
      case MacroAction::Type::CwId: sendCwId(); break;
    }
  }
}

namespace {
void onMacroEditResponse(AdwAlertDialog* d, const char* response, gpointer p) {
  if (g_strcmp0(response, "save") != 0) return;
  auto* cb = static_cast<std::function<void(const std::string&, const std::string&)>*>(p);
  auto* lbl = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(d), "label"));
  auto* tv = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(d), "text"));
  GtkTextBuffer* b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
  GtkTextIter s, e;
  gtk_text_buffer_get_bounds(b, &s, &e);
  gchar* t = gtk_text_buffer_get_text(b, &s, &e, FALSE);
  (*cb)(gtk_editable_get_text(GTK_EDITABLE(lbl)), t);
  g_free(t);
}
void freeStdFunction(gpointer p) {
  delete static_cast<std::function<void(const std::string&, const std::string&)>*>(p);
}
}  // namespace

void MainWindow::editMacro(int idx) {
  AdwDialog* dlg = adw_alert_dialog_new("Edit macro", nullptr);
  GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  GtkWidget* label = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(label), "Button label");
  gtk_editable_set_text(GTK_EDITABLE(label), activeMacros()[idx].label.c_str());
  GtkWidget* text = gtk_text_view_new();
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text), GTK_WRAP_WORD_CHAR);
  gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), activeMacros()[idx].text.c_str(), -1);
  GtkWidget* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), text);
  gtk_widget_set_size_request(scroll, 420, 120);
  GtkWidget* hint = gtk_label_new("Tags: <TX> <RX> <MYCALL> <CALL> <RST> <MYRST> <CNTR> <XCHG> <NAME> <MYNAME> <QTH> <MYQTH> <LOG> <CLRRX> <CLRTX> <INCR> <DECR> <TIME>");
  gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
  gtk_widget_add_css_class(hint, "caption");
  gtk_box_append(GTK_BOX(box), label);
  gtk_box_append(GTK_BOX(box), scroll);
  gtk_box_append(GTK_BOX(box), hint);
  adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dlg), box);
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dlg), "cancel", "Cancel", "save", "Save", nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dlg), "save", ADW_RESPONSE_SUGGESTED);
  adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dlg), "save");
  g_object_set_data(G_OBJECT(dlg), "label", label);
  g_object_set_data(G_OBJECT(dlg), "text", text);
  auto* cb = new std::function<void(const std::string&, const std::string&)>(
      [this, idx](const std::string& l, const std::string& t) {
        activeMacros()[idx].label = l;
        activeMacros()[idx].text = t;
        settings_.save();
        syncControlsFromSettings();
      });
  g_signal_connect_data(dlg, "response", G_CALLBACK(onMacroEditResponse), cb,
                        [](gpointer p, GClosure*) { freeStdFunction(p); }, static_cast<GConnectFlags>(0));
  adw_dialog_present(dlg, window_);
}

void MainWindow::onMacroClicked(GtkButton* b, gpointer p) {
  int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "macro-index"));
  static_cast<MainWindow*>(p)->runMacro(idx);
}

void MainWindow::onMacroRightClick(GtkGestureClick* g, int, double, double, gpointer p) {
  GtkWidget* b = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
  int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "macro-index"));
  static_cast<MainWindow*>(p)->editMacro(idx);
}

gboolean MainWindow::onShortcut(GtkWidget*, GVariant* args, gpointer p) {
  int idx = args ? g_variant_get_int32(args) : -1;
  static_cast<MainWindow*>(p)->runMacro(idx);
  return TRUE;
}

void MainWindow::sendCwId() {
  if (cw()) { toast("CW ID: not sent in CW, where the call is in the text"); return; }
  if (settings_.tx.cwIdText.empty() && settings_.myCall.empty()) { toast("CW ID: set your callsign in Preferences → Station"); return; }
  if (tx_.config().method != TxConfig::Method::Afsk && !settings_.tx.pttViaRig && !rig_.ownsPttLine())
    toast("CW ID with FSK keying needs PTT through the rig or on a serial line");
  tx_.sendCwId();
}

void MainWindow::startTune() {
  if (cwViaRig()) { toast("Tune is not available with the rig's CW keyer: use the rig's own tune"); return; }
  if (tx_.transmitting() && !tx_.tuning()) { toast("Stop transmitting first"); return; }
  if (sendsAudio() && !engine_.outputOpen()) { toast(std::string(modeName()) + " needs an audio output device (Preferences → Audio)"); return; }
  RttyParams p = activeRtty();
  if (settings_.netTx) p.markFreq += primaryAfc_;
  tx_.setParams(p);
  tx_.setPskCarrier(carrierHz() + (settings_.netTx ? primaryAfc_ : 0.0));
  if (!tx_.startTune()) toast("Tune failed");
}

void MainWindow::onTuneToggled(GtkToggleButton* b, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  if (gtk_toggle_button_get_active(b)) self->startTune();
  else if (self->tx_.tuning()) self->tx_.abortTx();
}

void MainWindow::updateRigControls() {
  gtk_widget_set_sensitive(rigCtlBox_, rigState_.connected);
  gtk_widget_set_visible(ifShiftRow_, rigState_.connected && rigHasIfShift_);
  wf_.setHoverBand(fixedToneRtty());
}

void MainWindow::onFilterNotify(GObject*, GParamSpec*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_) return;
  int i = static_cast<int>(gtk_drop_down_get_selected(GTK_DROP_DOWN(self->filterDrop_)));
  if (i <= 0 || !self->rig_.isOpen()) return;
  if (!self->rig_.setWidth(kFilterHz[i])) self->toast("Rig filter: " + self->rig_.state().error);
}

void MainWindow::onIfShiftChanged(GtkSpinButton* s, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (self->suppressControlEvents_ || !self->rig_.isOpen()) return;
  if (!self->rig_.setIfShift(gtk_spin_button_get_value_as_int(s))) self->toast("IF shift: " + self->rig_.state().error);
}

// ------------------------------------------------------ operating features

void MainWindow::clearTxBuffer() {
  if (!tx_.transmitting()) rxWhenTxEmpty_ = false;
  gtk_text_buffer_set_text(txBuf_, "", -1);
  GtkTextIter it;
  gtk_text_buffer_get_start_iter(txBuf_, &it);
  gtk_text_buffer_move_mark(txBuf_, txSentMark_, &it);
}

void MainWindow::clearUnsentTx() {
  if (!tx_.transmitting()) rxWhenTxEmpty_ = false;
  GtkTextIter a, b;
  gtk_text_buffer_get_iter_at_mark(txBuf_, &a, txSentMark_);
  gtk_text_buffer_get_end_iter(txBuf_, &b);
  gtk_text_buffer_delete(txBuf_, &a, &b);
}

std::string MainWindow::unsentTxText() const {
  GtkTextIter a, b;
  gtk_text_buffer_get_iter_at_mark(txBuf_, &a, txSentMark_);
  gtk_text_buffer_get_end_iter(txBuf_, &b);
  gchar* t = gtk_text_buffer_get_text(txBuf_, &a, &b, FALSE);
  std::string s = t ? t : "";
  g_free(t);
  return s;
}

void MainWindow::onTxEnded() {
  txEndedAt_ = g_get_monotonic_time();
  if (settings_.clearTxOnRx) clearTxBuffer();
  // End the transmitted line in every pane that showed it; the session file gets one line end.
  bool ended = false;
  for (size_t i = 0; i < rxBufs_.size(); ++i) {
    echoStarted_[i] = false;
    if (rxLineStart_[i]) continue;
    appendKeepingSelection(rxBufs_[i], "\n", 1);
    rxLineStart_[i] = true;
    if (i == 0) ended = true;
  }
  if (ended) sessionWrite("\n", true);
}

void MainWindow::setAutoCq(bool on) {
  autoCq_ = on;
  suppressControlEvents_ = true;
  gtk_check_button_set_active(GTK_CHECK_BUTTON(autoCqCheck_), on);
  suppressControlEvents_ = false;
  if (on) {
    // Start immediately if idle.
    txEndedAt_ = g_get_monotonic_time() - static_cast<int64_t>(settings_.autoCqIntervalSec) * G_USEC_PER_SEC - 1;
    toast("Auto CQ on: F" + std::to_string(settings_.autoCqMacro) + " every " + std::to_string(settings_.autoCqIntervalSec) + " s");
  }
}

}  // namespace gtty
