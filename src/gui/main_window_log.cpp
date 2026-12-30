// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// MainWindow: the log row, picking words from the receive panes, callbook lookup, ADIF export.
#include "main_window_impl.h"
#include "log_dialog.h"
#include "rx_word.h"

namespace gtty {

// ------------------------------------------------------------------ logging

namespace {
// Not1MM's main window, by its class and title, or nothing to do. X11 only: xdotool finds
// no windows under Wayland.
constexpr char kFindNot1mm[] =
    "WIN=$(xdotool search --onlyvisible --class '^not1mm$' | while read -r id; do "
    "name=$(xdotool getwindowname \"$id\" 2>/dev/null); "
    "case \"$name\" in *\"Not1MM v\"*) echo \"$id\"; break ;; esac; done); "
    "[ -n \"$WIN\" ] || exit 0; ";

// Runs a shell script without waiting for it. What comes from the receive pane is handed
// over as arguments ($1, $2, ...), never written into the script: the text was sent by
// someone else.
void runDetached(const std::string& script, const std::string& a1, const std::string& a2 = "", const std::string& a3 = "") {
  const char* argv[] = {"sh", "-c", script.c_str(), "gtty", a1.c_str(), a2.c_str(), a3.c_str(), nullptr};
  g_spawn_async(nullptr, const_cast<char**>(argv), nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, nullptr);
}
}  // namespace

void MainWindow::sendTokenToNot1mm(const std::string& token, bool advanceField, bool spaceBefore) const {
  if (!settings_.not1mmXdotool || token.empty()) return;
  int doubleClickMs = 0;
  if (GtkSettings* settings = gtk_settings_get_default()) {
    g_object_get(settings, "gtk-double-click-time", &doubleClickMs, nullptr);
  }
  const auto debounce = std::chrono::milliseconds(std::max(600, doubleClickMs));
  const auto now = std::chrono::steady_clock::now();
  if (token == lastNot1mmToken_ && now - lastNot1mmSent_ < debounce) return;
  lastNot1mmToken_ = token;
  lastNot1mmSent_ = now;
  // $1 the text, $2 a space before it (into the exchange field), $3 a space after it
  runDetached(std::string(kFindNot1mm) +
                  "xdotool windowactivate --sync \"$WIN\"; "
                  "[ \"$2\" = 1 ] && xdotool key space sleep 0.04; "
                  "xdotool type --delay 5 -- \"$1\"; "
                  "[ \"$3\" = 1 ] && xdotool key space; exit 0",
              token, spaceBefore ? "1" : "0", advanceField ? "1" : "0");
}

void MainWindow::sendKeyToNot1mm(const std::string& keyName) const {
  if (!settings_.not1mmXdotool || keyName.empty()) return;
  runDetached(std::string(kFindNot1mm) + "xdotool windowactivate --sync \"$WIN\" sleep 0.08 key --clearmodifiers \"$1\"", keyName);
}

void MainWindow::onRxRightClickEnter(GtkGestureClick* g, int, double, double, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (!self->settings_.not1mmXdotool) return;
  gtk_gesture_set_state(GTK_GESTURE(g), GTK_EVENT_SEQUENCE_CLAIMED);
  self->sendKeyToNot1mm("Return");
}

void MainWindow::pickWord(const std::string& wordIn) {
  const std::string word = upper(wordIn);
  RxSpan embedded{};
  if (looksLikeCallsign(word)) {
    gtk_editable_set_text(GTK_EDITABLE(callEntry_), word.c_str());
    sendTokenToNot1mm(word, false);
  } else if (findEmbeddedCall(word, highlightContext(), embedded) && embedded.mark != RxMark::MyCall) {
    // A known call with something stuck to it: take the call, not the junk.
    std::string call = word.substr(embedded.pos, embedded.len);
    gtk_editable_set_text(GTK_EDITABLE(callEntry_), call.c_str());
    sendTokenToNot1mm(call, false);
  } else if (word.size() == 3 && word[0] == '5' && std::isdigit(static_cast<unsigned char>(word[1])) && std::isdigit(static_cast<unsigned char>(word[2]))) {
    gtk_editable_set_text(GTK_EDITABLE(rstREntry_), word.c_str());
  } else if (std::all_of(word.begin(), word.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
    gtk_editable_set_text(GTK_EDITABLE(exchEntry_), word.c_str());
    sendTokenToNot1mm(word, false, true);
  } else if (std::all_of(word.begin(), word.end(), [](char c) { return std::isalpha(static_cast<unsigned char>(c)); }) && word.size() >= 2) {
    gtk_editable_set_text(GTK_EDITABLE(nameEntry_), word.c_str());
    if (word.size() == 2 || word.size() == 3) {
      const bool isIgnoredToken =
          word == "CQ" || word == "TU" || word == "BK" || word == "KN" ||
          word == "UR" || word == "QRZ" || word == "QSL" || word == "RST" ||
          word == "AGN" || word == "PSE";
      if (!isIgnoredToken) {
        sendTokenToNot1mm(word, false, true);
      }
    }
  }
}

bool MainWindow::rxTokenAt(GtkTextView* view, double x, double y, GtkTextIter* start, GtkTextIter* end, std::string* text) {
  int bx, by;
  gtk_text_view_window_to_buffer_coords(view, GTK_TEXT_WINDOW_WIDGET, static_cast<int>(x), static_cast<int>(y), &bx, &by);
  GtkTextIter it;
  // _at_position gives the character under the point; _at_location would give the next
  // one when the pointer is on the right half of a character.
  if (!gtk_text_view_get_iter_at_position(view, &it, nullptr, bx, by)) return false;
  // Past the end of a line the nearest character is returned: only take one the pointer is on.
  // The cells are whole pixels and the glyphs are not, so a column of pixels between two
  // characters can belong to neither cell: one pixel either side still counts.
  GdkRectangle cell;
  gtk_text_view_get_iter_location(view, &it, &cell);
  if (bx < cell.x - 1 || bx > cell.x + cell.width || by < cell.y || by >= cell.y + cell.height) return false;
  if (g_unichar_isspace(gtk_text_iter_get_char(&it))) return false;
  GtkTextIter a = it, b = it;
  while (!gtk_text_iter_is_start(&a)) {
    GtkTextIter prev = a;
    gtk_text_iter_backward_char(&prev);
    if (g_unichar_isspace(gtk_text_iter_get_char(&prev))) break;
    a = prev;
  }
  while (!gtk_text_iter_is_end(&b) && !g_unichar_isspace(gtk_text_iter_get_char(&b))) gtk_text_iter_forward_char(&b);
  gchar* w = gtk_text_buffer_get_text(gtk_text_view_get_buffer(view), &a, &b, FALSE);
  *text = w ? w : "";
  g_free(w);
  *start = a;
  *end = b;
  return !text->empty();
}

gboolean MainWindow::onRxQueryTooltip(GtkWidget* view, int x, int y, gboolean keyboard, GtkTooltip* tip, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  if (keyboard || self->audioMode()) return FALSE;   // no Baudot shifts to lose
  GtkTextIter a, b;
  std::string word;
  if (!self->rxTokenAt(GTK_TEXT_VIEW(view), x, y, &a, &b, &word)) return FALSE;
  bool toFigures = false;
  std::string other = baudot::otherShiftReading(word, self->settings_.rtty.variant, &toFigures);
  if (other.empty()) return FALSE;
  std::string text = other + (toFigures ? "  (if the figures shift was lost)" : "  (if the letters shift was lost)");
  gtk_tooltip_set_text(tip, text.c_str());
  // Tie the tip to the word, so that moving to the next word asks again.
  GdkRectangle ra, rb;
  gtk_text_view_get_iter_location(GTK_TEXT_VIEW(view), &a, &ra);
  GtkTextIter last = b;
  gtk_text_iter_backward_char(&last);
  gtk_text_view_get_iter_location(GTK_TEXT_VIEW(view), &last, &rb);
  if (ra.y == rb.y) {   // a word wrapped over two lines keeps the default area
    GdkRectangle area{ra.x, ra.y, rb.x + rb.width - ra.x, ra.height};
    gtk_text_view_buffer_to_window_coords(GTK_TEXT_VIEW(view), GTK_TEXT_WINDOW_WIDGET, area.x, area.y, &area.x, &area.y);
    gtk_tooltip_set_tip_area(tip, &area);
  }
  return TRUE;
}

void MainWindow::onRxSecondaryPressed(GtkGestureClick* g, int, double x, double y, gpointer p) {
  GtkWidget* w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
  static_cast<MainWindow*>(p)->prepareOtherShift(GTK_TEXT_VIEW(w), x, y);
  // Not claimed: the text view goes on to open its context menu, now with our item in it.
}

void MainWindow::prepareOtherShift(GtkTextView* view, double x, double y) {
  if (shiftFixBuf_) {
    gtk_text_buffer_delete_mark(shiftFixBuf_, shiftFixStart_);
    gtk_text_buffer_delete_mark(shiftFixBuf_, shiftFixEnd_);
    shiftFixBuf_ = nullptr;
  }
  for (GtkWidget* v : rxViews_)
    if (v) gtk_text_view_set_extra_menu(GTK_TEXT_VIEW(v), nullptr);
  if (audioMode()) return;   // no Baudot shifts to lose
  GtkTextIter a, b;
  std::string word;
  if (!rxTokenAt(view, x, y, &a, &b, &word)) return;
  std::string other = baudot::otherShiftReading(word, settings_.rtty.variant);
  if (other.empty()) return;
  shiftFixBuf_ = gtk_text_view_get_buffer(view);
  shiftFixStart_ = gtk_text_buffer_create_mark(shiftFixBuf_, nullptr, &a, TRUE);
  shiftFixEnd_ = gtk_text_buffer_create_mark(shiftFixBuf_, nullptr, &b, FALSE);
  shiftFixFrom_ = word;
  shiftFixTo_ = other;
  GMenu* menu = g_menu_new();
  std::string label = "Change \u201c" + word + "\u201d to \u201c" + other + "\u201d";
  // A literal underscore in the word would otherwise be read as a mnemonic.
  for (size_t i = label.find('_'); i != std::string::npos; i = label.find('_', i + 2)) label.insert(i, "_");
  g_menu_append(menu, label.c_str(), "win.other-shift");
  gtk_text_view_set_extra_menu(view, G_MENU_MODEL(menu));
  g_object_unref(menu);
}

void MainWindow::applyOtherShift() {
  if (!shiftFixBuf_) return;
  GtkTextIter a, b;
  gtk_text_buffer_get_iter_at_mark(shiftFixBuf_, &a, shiftFixStart_);
  gtk_text_buffer_get_iter_at_mark(shiftFixBuf_, &b, shiftFixEnd_);
  gchar* now = gtk_text_buffer_get_text(shiftFixBuf_, &a, &b, FALSE);
  bool same = now && shiftFixFrom_ == now;   // the pane may have been trimmed or cleared since
  g_free(now);
  if (!same) return;
  gtk_text_buffer_delete(shiftFixBuf_, &a, &b);
  gtk_text_buffer_insert(shiftFixBuf_, &a, shiftFixTo_.c_str(), -1);
  // Marks stay valid; the word no longer has another reading worth offering.
  shiftFixFrom_ = shiftFixTo_;
}

void MainWindow::pickContestWord(GtkTextView* view, const GtkTextIter& start, const std::string& token, size_t offset) {
  GtkTextIter line = start;
  gtk_text_iter_set_line_offset(&line, 0);
  gchar* before = gtk_text_buffer_get_text(gtk_text_view_get_buffer(view), &line, &start, FALSE);
  const ContestClick click = contestClickAt(before ? before : "", token, offset);
  g_free(before);
  if (!click.kind.empty()) contestClicks_.append(click.kind, click.word);
}

void MainWindow::onRxClicked(GtkGestureClick* g, int n, double x, double y, gpointer p) {
  GtkWidget* w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
  auto* self = static_cast<MainWindow*>(p);
  RxWord word;
  if (!rxWordAt(GTK_TEXT_VIEW(w), x, y, word)) return;
  if (n > 0 && n % 2 == 0) self->pickContestWord(GTK_TEXT_VIEW(w), word.start, word.text, word.offset);
  self->pickWord(word.text);
}

void MainWindow::onCallChanged(GtkEditable*, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  self->updateDupe();
  self->scheduleCallLookup();
  if (self->autoCq_ && gtk_editable_get_text(GTK_EDITABLE(self->callEntry_))[0] != '\0') self->setAutoCq(false);
}

void MainWindow::updateDupe() {
  std::string call = upper(gtk_editable_get_text(GTK_EDITABLE(callEntry_)));
  std::string band = bandForFrequency(dialFreqHz());
  bool dupe = !call.empty() && log_.isDupe(call, band, modeName());
  gtk_label_set_text(GTK_LABEL(dupeLabel_), dupe ? "DUPE" : "");
  if (!call.empty() && scp_.loaded() && call.size() >= 3) {
    auto partials = scp_.partials(call, 12);
    std::string s;
    for (const auto& c : partials) { if (!s.empty()) s += "  "; s += c; }
    gtk_label_set_text(GTK_LABEL(statusLabel_), s.empty() ? "" : ("SCP: " + s).c_str());
  }
}

void MainWindow::logQso() {
  Qso q;
  q.call = upper(gtk_editable_get_text(GTK_EDITABLE(callEntry_)));
  if (q.call.empty()) { toast("No callsign to log"); return; }
  q.freqHz = dialFreqHz();
  q.band = bandForFrequency(q.freqHz);
  q.mode = modeName();
  q.rstSent = gtk_editable_get_text(GTK_EDITABLE(rstSEntry_));
  q.rstRcvd = gtk_editable_get_text(GTK_EDITABLE(rstREntry_));
  q.exchRcvd = gtk_editable_get_text(GTK_EDITABLE(exchEntry_));
  q.name = gtk_editable_get_text(GTK_EDITABLE(nameEntry_));
  if (q.call == ctx_.call) { q.grid = ctx_.grid; q.qth = ctx_.qth; }  // from GridTracker, callbook or a previous QSO
  const int serial = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(serialSpin_));
  q.exchSent = sentExchange(serial);
  q.contest = settings_.contestId;
  std::string err;
  if (!log_.add(q, err)) { toast("Log failed: " + err); return; }
  updateQsoCount();   // the score with this QSO in it, which the N1MM packet reports
  refreshLogDialog(logWindow_);
  gtReportQso(q);
  fllogReportQso(q);
  xlogReportQso(q);
  n1mmReportQso(q, serial);
  uploadLogged(q);
  toast("Logged " + q.call);
  bandMapDirty_ = true;   // dupe coloring
  gtk_spin_button_spin(GTK_SPIN_BUTTON(serialSpin_), GTK_SPIN_STEP_FORWARD, 1);
  clearQsoFields();
}

std::string MainWindow::sentExchange(int serial) const {
  return expandExchange(settings_.contestId.empty() ? std::string() : settings_.contestExchange, serial);
}

void MainWindow::loadCountryFile() {
  if (settings_.ctyPath == ctyLoadedPath_ && cty_.loaded()) return;
  ctyLoadedPath_.clear();
  cty_ = CountryFile();
  // No file is the usual case until one is fetched: nothing to say then.
  if (settings_.ctyPath.empty() || !g_file_test(settings_.ctyPath.c_str(), G_FILE_TEST_EXISTS)) return;
  std::string err;
  if (cty_.load(settings_.ctyPath, err)) ctyLoadedPath_ = settings_.ctyPath;
  else toast("Country file: " + err);
}

void MainWindow::updateQsoCount() {
  score_ = ContestScore();
  scoreIds_.clear();
  std::string text, tip;
  if (settings_.contestId.empty()) {
    text = std::to_string(log_.count()) + " QSOs";
  } else {
    const std::vector<Qso> qsos = log_.forContest(settings_.contestId, settings_.contestSince);
    for (const Qso& q : qsos) scoreIds_.push_back(q.id);
    score_ = scoreContest(settings_.contestId, settings_.myCall, qsos, cty_);
    if (score_.scored) {
      text = std::to_string(score_.qsos) + " QSOs, " + std::to_string(score_.points) + " pts × " +
             std::to_string(score_.multTotal()) + " = " + std::to_string(score_.total());
      tip = settings_.contestId + ", claimed score:";
      for (int i = 0; i < 3; ++i)
        if (score_.multNames[i][0]) tip += std::string(i ? ", " : " ") + std::to_string(score_.mults[i]) + " " + score_.multNames[i];
      tip += "; " + std::to_string(score_.dupes) + " dupes. " + std::to_string(log_.count()) + " QSOs in the logbook.";
    } else {
      text = std::to_string(log_.count()) + " QSOs (" + std::to_string(qsos.size()) + " in the contest)";
      if (const ContestDef* def = findContest(settings_.contestId); def && def->scoring != ContestScoring::None)
        tip = !cty_.loaded() ? "No score: there is no country file (Preferences → Station)"
                             : "No score: the country file does not know your callsign (Preferences → Station)";
    }
  }
  gtk_label_set_text(GTK_LABEL(qsoCountLabel_), text.c_str());
  gtk_widget_set_tooltip_text(qsoCountLabel_, tip.empty() ? nullptr : tip.c_str());
}

std::string MainWindow::countryNote(const std::string& call) const {
  if (!cty_.loaded()) return "";
  const CountryInfo c = cty_.lookup(call);
  if (!c.found) return c.maritime ? "at sea" : "";
  std::string note = c.name + ", " + c.continent + ", zone " + std::to_string(c.cqZone);
  if (!score_.scored) return note;
  // What the score would gain from this station now, on this band, with what is in Exch rcvd.
  std::vector<Qso> qsos = log_.forContest(settings_.contestId, settings_.contestSince);
  Qso next;
  next.call = call;
  next.band = bandForFrequency(dialFreqHz());
  next.exchRcvd = gtk_editable_get_text(GTK_EDITABLE(exchEntry_));
  qsos.push_back(next);
  const ContestScore with = scoreContest(settings_.contestId, settings_.myCall, qsos, cty_);
  const QsoScore& q = with.perQso.back();
  if (q.dupe || !q.counted) return note;
  std::string gain;
  for (int i = 0; i < 3; ++i) {
    if (!q.mult[i]) continue;
    std::string kind = with.multNames[i];        // one of them: "countries" -> "country"
    if (kind == "countries") kind = "country";
    else if (kind == "prefixes") kind = "prefix";
    else if (!kind.empty() && kind.back() == 's') kind.pop_back();
    gain += (gain.empty() ? "" : ", ") + kind;
  }
  note += " · " + std::to_string(q.points) + (q.points == 1 ? " pt" : " pts");
  if (!gain.empty()) note += " · NEW " + gain;
  return note;
}

void MainWindow::clearQsoFields() {
  ctx_.call.clear();
  ctx_.grid.clear();
  ctx_.qth.clear();
  lookedUpCall_.clear();
  callInfo_.clear();
  gtk_label_set_text(GTK_LABEL(callInfoLabel_), "");
  gtk_editable_set_text(GTK_EDITABLE(callEntry_), "");
  gtk_editable_set_text(GTK_EDITABLE(rstREntry_), "599");
  gtk_editable_set_text(GTK_EDITABLE(rstSEntry_), "599");
  gtk_editable_set_text(GTK_EDITABLE(exchEntry_), "");
  gtk_editable_set_text(GTK_EDITABLE(nameEntry_), "");
}

void MainWindow::switchLogbook(const std::string& path) {
  if (path.empty() || path == openLogPath_) return;
  log_.close();
  std::string err;
  if (!log_.open(path, err)) {
    toast("Logbook: " + err);
    // Back to the one that was open, which is still the one the settings name.
    std::string dummy;
    if (!openLogPath_.empty() && !log_.open(openLogPath_, dummy)) openLogPath_.clear();
    refreshLogDialog(logWindow_);
    return;
  }
  uploadsOut_.clear();   // answers still to come are about the other logbook's QSOs
  openLogPath_ = path;
  settings_.logDbPath = path;
  settings_.save();
  updateQsoCount();
  updateDupe();
  bandMapDirty_ = true;
  openN1mm();
  refreshLogDialog(logWindow_, openLogPath_);
  gchar* base = g_path_get_basename(path.c_str());
  toast(std::string("Logbook: ") + base);
  g_free(base);
}

void MainWindow::openLogDialog() {
  if (!log_.isOpen()) {
    toast("Logbook is not open");
    return;
  }
  if (logWindow_) {
    gtk_window_present(GTK_WINDOW(logWindow_));
    return;
  }
  logWindow_ = showLogDialog(
      window_, log_, openLogPath_,
      [this] {
        updateQsoCount();
        updateDupe();
        bandMapDirty_ = true;
      },
      [this](const std::string& path) { switchLogbook(path); });
  g_signal_connect(logWindow_, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer p) {
    static_cast<MainWindow*>(p)->logWindow_ = nullptr;
  }), this);
}

void MainWindow::exportAdif() {
  GtkFileDialog* d = gtk_file_dialog_new();
  gtk_file_dialog_set_initial_name(d, "gtty-log.adi");
  gtk_file_dialog_save(d, GTK_WINDOW(window_), nullptr, onAdifSaved, this);
}

void MainWindow::onAdifSaved(GObject* src, GAsyncResult* res, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  GError* err = nullptr;
  GFile* f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);
  if (!f) { if (err) g_error_free(err); return; }
  gchar* path = g_file_get_path(f);
  std::string e;
  if (self->log_.exportAdif(path, e)) self->toast(std::string("Exported to ") + path);
  else self->toast("Export failed: " + e);
  g_free(path);
  g_object_unref(f);
}

// The log of the contest set under Preferences → Contest, for the sponsor's robot.
void MainWindow::exportCabrillo() {
  if (settings_.contestId.empty()) { toast("No contest is set: Preferences → Contest"); return; }
  if (log_.countContest(settings_.contestId, settings_.contestSince) == 0) {
    toast("No QSOs logged in " + settings_.contestId + (settings_.contestSince.empty() ? "" : " since " + settings_.contestSince));
    return;
  }
  std::string name = settings_.myCall.empty() ? std::string("gtty") : upper(settings_.myCall);
  for (char& c : name) if (c == '/') c = '-';
  GtkFileDialog* d = gtk_file_dialog_new();
  gtk_file_dialog_set_initial_name(d, (name + ".log").c_str());
  gtk_file_dialog_save(d, GTK_WINDOW(window_), nullptr, onCabrilloSaved, this);
}

void MainWindow::onCabrilloSaved(GObject* src, GAsyncResult* res, gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  GError* err = nullptr;
  GFile* f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);
  if (!f) { if (err) g_error_free(err); return; }
  const Settings& s = self->settings_;
  CabrilloHeader h;
  h.contest = s.contestId;
  h.callsign = s.myCall;
  h.location = s.cabLocation;
  h.categoryOperator = s.cabOperator;
  h.categoryAssisted = s.cabAssisted ? "ASSISTED" : "NON-ASSISTED";
  h.categoryBand = s.cabBand;
  h.categoryPower = s.cabPower;
  h.categoryTransmitter = s.cabTransmitter;
  h.categoryOverlay = s.cabOverlay;
  h.categoryStation = s.cabStation;
  h.club = s.cabClub;
  h.operators = s.cabOperators;
  h.name = s.cabName;
  h.email = s.cabEmail;
  h.gridLocator = s.myGrid;
  h.createdBy = std::string("gtty ") + gtty::version();
  for (size_t a = 0; a <= s.cabAddress.size();) {
    size_t b = s.cabAddress.find(';', a);
    if (b == std::string::npos) b = s.cabAddress.size();
    h.address.push_back(s.cabAddress.substr(a, b - a));
    a = b + 1;
  }
  if (!s.cabSoapbox.empty()) h.soapbox.push_back(s.cabSoapbox);
  self->updateQsoCount();
  if (self->score_.scored) h.claimedScore = std::to_string(self->score_.total());
  const std::vector<Qso> qsos = self->log_.forContest(s.contestId, s.contestSince);
  gchar* path = g_file_get_path(f);
  std::string e;
  if (writeCabrillo(path, h, qsos, e)) self->toast(std::to_string(qsos.size()) + " QSOs exported to " + path);
  else self->toast("Export failed: " + e);
  g_free(path);
  g_object_unref(f);
}

void MainWindow::scheduleCallLookup() {
  if (callLookupId_) g_source_remove(callLookupId_);
  callLookupId_ = g_timeout_add(600, onCallLookupTimeout, this);
}

gboolean MainWindow::onCallLookupTimeout(gpointer p) {
  auto* self = static_cast<MainWindow*>(p);
  self->callLookupId_ = 0;
  self->lookupCall();
  return G_SOURCE_REMOVE;
}

void MainWindow::lookupCall() {
  std::string call = upper(gtk_editable_get_text(GTK_EDITABLE(callEntry_)));
  if (call == lookedUpCall_) return;
  lookedUpCall_ = call;
  callInfo_.clear();
  if (call.size() < 3 || !looksLikeCallsign(call)) { gtk_label_set_text(GTK_LABEL(callInfoLabel_), ""); return; }
  auto prev = log_.find(call);
  if (!prev.empty()) {
    const Qso& last = prev[0];
    callInfo_ = "Wkd " + std::to_string(prev.size()) + "×, last " + last.timeUtc.substr(0, 10) + " " + last.band;
    if (!last.name.empty()) callInfo_ += " " + last.name;
    if (settings_.callbookAutoFill) {
      if (gtk_editable_get_text(GTK_EDITABLE(nameEntry_))[0] == '\0' && !last.name.empty())
        gtk_editable_set_text(GTK_EDITABLE(nameEntry_), last.name.c_str());
      ctx_.call = call;
      if (ctx_.qth.empty()) ctx_.qth = last.qth;
      if (ctx_.grid.empty()) ctx_.grid = last.grid;
    }
  } else {
    callInfo_ = "New";
  }
  if (const std::string where = countryNote(call); !where.empty()) callInfo_ += " · " + where;
  gtk_label_set_text(GTK_LABEL(callInfoLabel_), callInfo_.c_str());
  if (callbook_.enabled()) callbook_.lookup(call);
}

void MainWindow::applyCallbook(const CallbookResult& r) {
  if (r.call != lookedUpCall_) return;
  if (!r.found) {
    if (r.error == "Not found") {
      gtk_label_set_text(GTK_LABEL(callInfoLabel_), (callInfo_ + " · not in callbook").c_str());
    } else if (!r.error.empty() && r.error != lastCallbookError_) {
      lastCallbookError_ = r.error;
      toast(r.error);
    }
    return;
  }
  std::string s = r.summary();
  gtk_label_set_text(GTK_LABEL(callInfoLabel_), (callInfo_.empty() ? s : callInfo_ + " · " + s).c_str());
  if (!settings_.callbookAutoFill) return;
  if (gtk_editable_get_text(GTK_EDITABLE(nameEntry_))[0] == '\0' && !r.name.empty())
    gtk_editable_set_text(GTK_EDITABLE(nameEntry_), r.name.substr(0, r.name.find(' ')).c_str());
  ctx_.call = r.call;
  if (!r.qth.empty()) ctx_.qth = r.state.empty() ? r.qth : r.qth + " " + r.state;
  if (ctx_.grid.empty()) ctx_.grid = r.grid;
}

namespace {
CallbookConfig callbookConfig(const Settings& s) {
  CallbookConfig cb;
  cb.provider = s.callbookProvider == 1 ? CallbookConfig::Provider::Qrz
              : s.callbookProvider == 2 ? CallbookConfig::Provider::HamQth : CallbookConfig::Provider::None;
  cb.username = s.callbookUser;
  cb.password = s.callbookPass;
  return cb;
}
}  // namespace

void MainWindow::openCallbook() {
  const CallbookConfig cb = callbookConfig(settings_);
  callbook_.onResult = [this](const CallbookResult& r) { events_.push(CallbookEvent{r}); };
  callbook_.configure(cb);
  if (cb.provider != CallbookConfig::Provider::None && !Callbook::available()) toast("Callbook lookups need a build with libcurl");
  syncCallbookSecret();
}

// Passwords and keys belong in the system keyring, not in the configuration file (which
// gets copied about). Called whenever the settings were loaded or changed: fetches the
// one a configuration says is in the keyring, puts one that was typed or is still in the
// file there, and takes it out again when the field was emptied. With no keyring to be
// had, it stays in the file as before.
void MainWindow::syncSecret(SecretSlot& slot, const SecretSpec& spec) {
  if (!secrets::available()) return;
  const secrets::Key key = spec.key();
  if (key.user.empty()) return;
  std::string& value = settings_.*spec.value;
  bool& inKeyring = settings_.*spec.inKeyring;
  const std::string id = settings_.profile + '\n' + key.service + '\n' + key.user;
  // Still the configuration and account the question was asked for, when the answer comes?
  auto current = [this, id, keyNow = spec.key] {
    const secrets::Key k = keyNow();
    return id == settings_.profile + '\n' + k.service + '\n' + k.user;
  };
  SecretSlot* sl = &slot;

  // The account was changed in this configuration (another username, another service):
  // what the keyring holds for the old one would stay there for good. Another
  // configuration being loaded is not that: its account is its own.
  if (spec.forgetOldAccount && !slot.stored.empty() && slot.profile == settings_.profile &&
      (slot.key.service != key.service || slot.key.user != key.user)) {
    secrets::clear(slot.key);
    slot.stored.clear();
  }

  if (inKeyring && id != slot.id && value.empty()) {
    slot.id = id;
    slot.stored.clear();
    secrets::lookup(key, secretCancel_, [this, current, sl, spec](bool found, const std::string& pw, const std::string& err) {
      if (!current() || !(settings_.*spec.value).empty()) return;
      if (!found) {
        toast(err.empty() ? "The " + spec.what + " is not in " + secrets::backendName() + ": enter it under Preferences → " + spec.where
                          : "The " + spec.what + ": " + err);
        return;
      }
      settings_.*spec.value = sl->stored = pw;
      sl->profile = settings_.profile;
      sl->key = spec.key();
      if (spec.fetched) spec.fetched();
    });
    return;
  }
  if (inKeyring && id == slot.id && value == slot.stored) return;   // as it is
  if (value.empty()) {
    if (inKeyring) {   // the field was emptied: forget it there too
      secrets::clear(key);
      inKeyring = false;
      slot.stored.clear();
      settings_.save();
    }
    return;
  }
  // Typed in, changed, or still in the file from before there was a keyring to put it in.
  const std::string pw = value;
  secrets::store(key, pw, secretCancel_, [this, current, sl, spec, id, pw](bool ok, const std::string& err) {
    if (!current() || settings_.*spec.value != pw) return;
    bool& kept = settings_.*spec.inKeyring;
    if (ok) {
      sl->id = id;
      sl->stored = pw;
      sl->profile = settings_.profile;
      sl->key = spec.key();
      if (!kept) { kept = true; settings_.save(); }   // out of the file
      return;
    }
    if (kept) { kept = false; settings_.save(); }     // not lost: back in the file
    if (!secretWarned_) {
      secretWarned_ = true;
      toast(std::string("No answer from ") + secrets::backendName() + ": passwords and keys stay in the configuration file");
      g_message("%s not stored in the keyring: %s", spec.what.c_str(), err.c_str());
    }
  });
}

void MainWindow::syncCallbookSecret() {
  if (settings_.callbookProvider == 0) return;
  SecretSpec spec;
  spec.value = &Settings::callbookPass;
  spec.inKeyring = &Settings::callbookPassInKeyring;
  spec.key = [this] { return secrets::Key{settings_.callbookProvider == 1 ? "qrz" : "hamqth", settings_.callbookProvider == 0 ? "" : settings_.callbookUser}; };
  spec.what = "callbook password";
  spec.where = "Callbook";
  spec.forgetOldAccount = true;
  spec.fetched = [this] { callbook_.configure(callbookConfig(settings_)); };
  syncSecret(callbookSecret_, spec);
}

}  // namespace gtty
