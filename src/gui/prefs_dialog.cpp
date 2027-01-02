// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "prefs_dialog.h"
#include "secret_store.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/audio/audio_engine.h"
#include "core/log/callbook.h"
#include "core/log/contest.h"
#include "core/log/logbook.h"
#include "core/log/log_upload.h"
#include "core/modem/codec2_demod.h"
#include "core/modem/decoder_bank.h"
#include "core/rig/rig_control.h"
#include "core/rig/serial_ports.h"

namespace gtty {

namespace {

const int kRadioDecoderBauds[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
const int kRadioDecoderBaudCount = 8;
// Offered in the rig's serial speed list; any other speed can be typed in.
const int kSerialSpeeds[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400};

struct Prefs {
  Settings* s;
  std::function<void()> onApply;
  std::vector<std::string> inputs, outputs;
  std::vector<RigModelInfo> models;
  GtkWidget *inDev, *outDev, *inChan, *outChan;
  GtkWidget *rigEnabled, *rigModel, *rigDevice, *rigBaud, *pttType, *pttDevice, *pollMs, *manualDial, *rigFilter;
  GtkWidget *monitorLevel, *cwIdAtEnd, *cwIdText, *cwIdWpm, *cwIdTone, *tuneTimeout;
  GtkWidget *clEnabled, *clHost, *clPort, *clLogin, *clCommands, *clRttyOnly, *clMaxAge, *clThisBand;
  GtkWidget *cbProvider, *cbUser, *cbPass, *cbAutoFill;
  struct DecRows { GtkWidget *enabled = nullptr, *show = nullptr, *votes = nullptr, *mode = nullptr, *filterBits = nullptr, *window = nullptr, *atcTau = nullptr; };
  std::vector<DecRows> dec;
  GtkWidget *showVote, *voteAbove, *skimmer, *skimmerStep, *skimmerCalls, *radioDec, *radioDecDevice, *radioDecBaud;
  GtkWidget *baud, *mark, *space, *preset, *stopBits, *variant, *uos, *afcRange, *spectralAfc, *adaptiveNotch, *netTx, *followSideband;
  bool applyingPreset = false;
  GtkWidget *txMethod, *fskDevice, *fskInvert, *tinyfskPtt, *diddle, *wrapColumn, *afskLevel, *pttViaRig, *txMode, *preamble, *pttLead;
  GtkWidget *pskTxMode, *pskPreamble, *pskPostamble, *pskLevel, *pskCarrier, *pskAfcRange;
  GtkWidget *oliviaSearch, *oliviaHold, *oliviaEdgeTones, *cwTone, *cwMethod, *cwKeyerDevice, *cwWpm, *cwTxMode;
  GtkWidget *autoRx, *autoRxDelay, *clearTxOnRx, *wordMode, *autoCqInterval, *autoCqMacro;
  GtkWidget *rxTimestamps, *rxLogToFile, *rxLogDir;
  GtkWidget *rpcEnabled, *rpcBind, *rpcPort;
  GtkWidget *fllogEnabled, *fllogHost, *fllogPort;
  GtkWidget *xlogEnabled, *xlogHost, *xlogPort;
  GtkWidget *lotwUpload, *tqslPath, *lotwLocation, *qrzLogUpload, *qrzLogKey;
  GtkWidget *wavelogUpload, *wavelogUrl, *wavelogStation, *wavelogKey;
  GtkWidget *wrlUpload, *wrlKey, *wrlLogbook;
  GtkWidget *spotEnabled, *spotCqOnly, *spotBind, *spotPort;
  GtkWidget* pskrEnabled;
  GtkWidget *myCall, *myName, *myQth, *myGrid;
  GtkWidget *ctyPath;
  GtkWidget *scpPath, *logPath, *wfLo, *wfHi, *wfDir, *fontSize, *theme, *modemOnly, *sidebarLeft, *scopeStyle;
  GtkWidget *gtEnabled, *gtHost, *gtPort, *gtDecodes, *gtLogged, *gtReply;
  GtkWidget *n1mmEnabled, *n1mmHost, *n1mmPort, *n1mmContacts, *n1mmRadio;
  GtkWidget *not1mmXdotool;
  GtkWidget *contestId, *contestExchange, *contestSince;
  GtkWidget *cabLocation, *cabOperator, *cabAssisted, *cabBand, *cabPower, *cabTransmitter, *cabOverlay, *cabStation;
  GtkWidget *cabClub, *cabOperators, *cabName, *cabEmail, *cabAddress, *cabSoapbox;
  std::vector<GtkWidget*> bandRows, pskBandRows, oliviaBandRows, cwBandRows;
  struct MacroRows {
    std::vector<GtkWidget*> labels;
    std::vector<GtkWidget*> texts;
  };
  std::vector<MacroRows> macroRows;
};

// The pages sit in a view stack in a window of their own: an AdwPreferencesDialog is
// drawn inside the main window at a fixed size and cannot be resized (issue #50).
// A page is a scrolled column of groups, spaced as an AdwPreferencesPage spaces them but
// without its width limit (a clamp of about 600 px), so the rows widen with the window.
GtkWidget* page(GtkWidget* stack, const char* title, const char* icon) {
  GtkWidget* column = gtk_box_new(GTK_ORIENTATION_VERTICAL, 24);
  gtk_widget_set_margin_top(column, 24);
  gtk_widget_set_margin_bottom(column, 24);
  gtk_widget_set_margin_start(column, 12);
  gtk_widget_set_margin_end(column, 12);
  GtkWidget* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), column);
  adw_view_stack_add_titled_with_icon(ADW_VIEW_STACK(stack), scroll, title, title, icon);
  return column;
}
GtkWidget* group(GtkWidget* pg, const char* title) {
  GtkWidget* g = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(g), title);
  gtk_box_append(GTK_BOX(pg), g);
  return g;
}
GtkWidget* entry(GtkWidget* g, const char* title, const std::string& value) {
  GtkWidget* r = adw_entry_row_new();
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), title);
  gtk_editable_set_text(GTK_EDITABLE(r), value.c_str());
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), r);
  return r;
}
GtkWidget* macroTextRow(GtkWidget* g, const char* title, const std::string& value) {
  GtkWidget* r = adw_action_row_new();
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), title);
  GtkWidget* view = gtk_text_view_new();
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
  gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), value.c_str(), -1);
  GtkWidget* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
  gtk_widget_set_size_request(scroll, 420, 64);
  adw_action_row_add_suffix(ADW_ACTION_ROW(r), scroll);
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), r);
  return view;
}
std::string macroText(GtkWidget* view) {
  GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
  GtkTextIter start, end;
  gtk_text_buffer_get_bounds(buffer, &start, &end);
  gchar* value = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
  std::string result = value ? value : "";
  g_free(value);
  return result;
}
GtkWidget* secretEntry(GtkWidget* g, const char* title, const std::string& value) {
  GtkWidget* r = adw_password_entry_row_new();
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), title);
  gtk_editable_set_text(GTK_EDITABLE(r), value.c_str());
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), r);
  return r;
}
// A line of small print under the rows of a group.
void note(GtkWidget* g, const std::string& textOfNote) {
  GtkWidget* l = gtk_label_new(textOfNote.c_str());
  gtk_widget_add_css_class(l, "dim-label");
  gtk_widget_add_css_class(l, "caption");
  gtk_label_set_wrap(GTK_LABEL(l), TRUE);
  gtk_label_set_xalign(GTK_LABEL(l), 0.f);
  gtk_widget_set_margin_top(l, 6);
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), l);
}
// A flat button in a pick list: clicking it puts value into the entry row and closes
// the list.
GtkWidget* pickButton(gpointer row, const std::string& value, const std::string& label) {
  GtkWidget* b = gtk_button_new();
  gtk_widget_add_css_class(b, "flat");
  GtkWidget* l = gtk_label_new(label.c_str());
  gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
  gtk_button_set_child(GTK_BUTTON(b), l);
  g_object_set_data_full(G_OBJECT(b), "gtty-value", g_strdup(value.c_str()), g_free);
  g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkButton* btn, gpointer r) {
    gtk_editable_set_text(GTK_EDITABLE(r), static_cast<const char*>(g_object_get_data(G_OBJECT(btn), "gtty-value")));
    if (GtkWidget* p = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER)) gtk_popover_popdown(GTK_POPOVER(p));
  }), row);
  return b;
}
// A drop-down button at the end of an entry row, opening pop.
void addPickButton(GtkWidget* row, GtkWidget* pop, const char* tooltip) {
  GtkWidget* btn = gtk_menu_button_new();
  gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(btn), "pan-down-symbolic");
  gtk_menu_button_set_popover(GTK_MENU_BUTTON(btn), pop);
  gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
  gtk_widget_add_css_class(btn, "flat");
  gtk_widget_set_tooltip_text(btn, tooltip);
  adw_entry_row_add_suffix(ADW_ENTRY_ROW(row), btn);
}
// The ports are listed afresh each time the list opens, so a USB cable plugged in with
// Preferences open shows up. Picking one fills the field, which stays free to type in.
void fillPortList(GtkPopover* pop, gpointer row) {
  GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  bool offerNet = g_object_get_data(G_OBJECT(row), "gtty-offer-net") != nullptr;
  std::vector<SerialPortInfo> ports = listSerialPorts();
  if (offerNet) ports.push_back({"localhost:4532", "rigctld on this machine (NET rigctl)"});
  for (const auto& p : ports)
    gtk_box_append(GTK_BOX(box), pickButton(row, p.path, p.detail.empty() ? p.path : p.path + "  (" + p.detail + ")"));
  if (ports.empty()) {
    GtkWidget* l = gtk_label_new("No serial ports found");
    gtk_widget_add_css_class(l, "dim-label");
    gtk_widget_set_margin_top(l, 6); gtk_widget_set_margin_bottom(l, 6);
    gtk_widget_set_margin_start(l, 6); gtk_widget_set_margin_end(l, 6);
    gtk_box_append(GTK_BOX(box), l);
  }
  GtkWidget* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
  gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll), TRUE);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 320);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), box);
  gtk_popover_set_child(pop, scroll);
}
// An entry row for a serial device, with a button listing the ports found. offerNet adds
// rigctld's address, for the Hamlib device field.
GtkWidget* deviceEntry(GtkWidget* g, const char* title, const std::string& value, bool offerNet = false) {
  GtkWidget* r = entry(g, title, value);
  if (offerNet) g_object_set_data(G_OBJECT(r), "gtty-offer-net", GINT_TO_POINTER(1));
  GtkWidget* pop = gtk_popover_new();
  g_signal_connect(pop, "show", G_CALLBACK(fillPortList), r);
  addPickButton(r, pop, "Serial ports found on this computer");
  return r;
}
// The serial speed as typed: blank (or 0) for the backend's default, otherwise a whole
// number of bits per second. -1 when it is neither.
int parseSerialSpeed(const std::string& t) {
  size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
  if (a == std::string::npos) return 0;
  std::string v = t.substr(a, b - a + 1);
  if (v.size() > 7 || v.find_first_not_of("0123456789") != std::string::npos) return -1;
  return std::stoi(v);
}
// An entry row for a serial speed, with a list of the common ones. Any other speed can
// be typed; a field that is not a number is marked and leaves the saved speed as it was.
GtkWidget* speedEntry(GtkWidget* g, const char* title, int value) {
  GtkWidget* r = entry(g, title, value > 0 ? std::to_string(value) : "");
  g_signal_connect(r, "changed", G_CALLBACK(+[](GtkEditable* e, gpointer) {
    if (parseSerialSpeed(gtk_editable_get_text(e)) < 0) gtk_widget_add_css_class(GTK_WIDGET(e), "error");
    else gtk_widget_remove_css_class(GTK_WIDGET(e), "error");
  }), nullptr);
  GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_append(GTK_BOX(box), pickButton(r, "", "Rig default"));
  for (int v : kSerialSpeeds) gtk_box_append(GTK_BOX(box), pickButton(r, std::to_string(v), std::to_string(v)));
  GtkWidget* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
  gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll), TRUE);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 320);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), box);
  GtkWidget* pop = gtk_popover_new();
  gtk_popover_set_child(GTK_POPOVER(pop), scroll);
  addPickButton(r, pop, "Common serial speeds");
  return r;
}
GtkWidget* spin(GtkWidget* g, const char* title, double lo, double hi, double step, double value, int digits = 0) {
  GtkWidget* r = adw_spin_row_new_with_range(lo, hi, step);
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), title);
  adw_spin_row_set_digits(ADW_SPIN_ROW(r), digits);
  adw_spin_row_set_value(ADW_SPIN_ROW(r), value);
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), r);
  return r;
}
GtkWidget* toggle(GtkWidget* g, const char* title, bool value, const char* subtitle = nullptr) {
  GtkWidget* r = adw_switch_row_new();
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), title);
  if (subtitle) adw_action_row_set_subtitle(ADW_ACTION_ROW(r), subtitle);
  adw_switch_row_set_active(ADW_SWITCH_ROW(r), value);
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), r);
  return r;
}
// A popover list factory whose items show the whole string: the default one ellipsizes them
// to a narrow popover, so similar long names (sound card devices) can't be told apart.
// Each item keeps the checkmark on the row's current selection.
GtkListItemFactory* wideListFactory(GtkWidget* row) {
  GtkListItemFactory* f = gtk_signal_list_item_factory_new();
  g_signal_connect(f, "setup", G_CALLBACK(+[](GtkSignalListItemFactory*, GObject* obj, gpointer) {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* label = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 70);
    gtk_widget_set_hexpand(label, TRUE);
    GtkWidget* check = gtk_image_new_from_icon_name("object-select-symbolic");
    gtk_box_append(GTK_BOX(box), label);
    gtk_box_append(GTK_BOX(box), check);
    gtk_list_item_set_child(GTK_LIST_ITEM(obj), box);
  }), nullptr);
  g_signal_connect(f, "bind", G_CALLBACK(+[](GtkSignalListItemFactory*, GObject* obj, gpointer r) {
    GtkListItem* item = GTK_LIST_ITEM(obj);
    GtkWidget* box = gtk_list_item_get_child(item);
    GtkWidget* label = gtk_widget_get_first_child(box);
    gtk_label_set_text(GTK_LABEL(label), gtk_string_object_get_string(GTK_STRING_OBJECT(gtk_list_item_get_item(item))));
    auto update = +[](GObject* row, GParamSpec*, gpointer li) {
      GtkListItem* it = GTK_LIST_ITEM(li);
      GtkWidget* c = gtk_widget_get_last_child(gtk_list_item_get_child(it));
      gtk_widget_set_opacity(c, adw_combo_row_get_selected(ADW_COMBO_ROW(row)) == gtk_list_item_get_position(it) ? 1 : 0);
    };
    update(G_OBJECT(r), nullptr, item);
    gulong id = g_signal_connect(r, "notify::selected", G_CALLBACK(update), item);
    g_object_set_data(obj, "sel-handler", reinterpret_cast<gpointer>(static_cast<guintptr>(id)));
  }), row);
  g_signal_connect(f, "unbind", G_CALLBACK(+[](GtkSignalListItemFactory*, GObject* obj, gpointer r) {
    auto id = static_cast<gulong>(reinterpret_cast<guintptr>(g_object_get_data(obj, "sel-handler")));
    if (id) g_signal_handler_disconnect(r, id);
    g_object_set_data(obj, "sel-handler", nullptr);
  }), row);
  return f;
}
// longValues: list the choices in full (wideListFactory) and show the selection as the row's
// subtitle, which gets the full row width, instead of truncated beside the title.
GtkWidget* combo(GtkWidget* g, const char* title, const std::vector<std::string>& items, int selected, bool search = false,
                 bool longValues = false) {
  GtkWidget* r = adw_combo_row_new();
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), title);
  if (longValues) {
    adw_combo_row_set_use_subtitle(ADW_COMBO_ROW(r), TRUE);
    GtkListItemFactory* f = wideListFactory(r);
    adw_combo_row_set_list_factory(ADW_COMBO_ROW(r), f);
    g_object_unref(f);
  }
  std::vector<const char*> arr;
  for (const auto& s : items) arr.push_back(s.c_str());
  arr.push_back(nullptr);
  adw_combo_row_set_model(ADW_COMBO_ROW(r), G_LIST_MODEL(gtk_string_list_new(arr.data())));
  if (search) {
    adw_combo_row_set_enable_search(ADW_COMBO_ROW(r), TRUE);
    adw_combo_row_set_expression(ADW_COMBO_ROW(r), gtk_property_expression_new(GTK_TYPE_STRING_OBJECT, nullptr, "string"));
  }
  if (selected >= 0 && selected < static_cast<int>(items.size())) adw_combo_row_set_selected(ADW_COMBO_ROW(r), selected);
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), r);
  return r;
}
std::string text(GtkWidget* w) { return gtk_editable_get_text(GTK_EDITABLE(w)); }
double value(GtkWidget* w) { return adw_spin_row_get_value(ADW_SPIN_ROW(w)); }
bool active(GtkWidget* w) { return adw_switch_row_get_active(ADW_SWITCH_ROW(w)); }
int selected(GtkWidget* w) { return static_cast<int>(adw_combo_row_get_selected(ADW_COMBO_ROW(w))); }

// The choices of the Cabrillo header that have a fixed list. The first is the default.
const std::vector<std::string> kCabOperators = {"SINGLE-OP", "MULTI-OP", "CHECKLOG"};
const std::vector<std::string> kCabBands = {"ALL", "160M", "80M", "40M", "20M", "15M", "10M"};
const std::vector<std::string> kCabPowers = {"LOW", "HIGH", "QRP"};
const std::vector<std::string> kCabTransmitters = {"ONE", "TWO", "UNLIMITED"};
int indexIn(const std::vector<std::string>& items, const std::string& value) {
  for (size_t i = 0; i < items.size(); ++i) if (items[i] == value) return static_cast<int>(i);
  return 0;
}
const std::string& chosen(const std::vector<std::string>& items, GtkWidget* row) {
  return items[static_cast<size_t>(std::clamp(selected(row), 0, static_cast<int>(items.size()) - 1))];
}
std::string trimmed(const std::string& v) {
  size_t a = v.find_first_not_of(" \t");
  if (a == std::string::npos) return "";
  return v.substr(a, v.find_last_not_of(" \t") - a + 1);
}
std::string upperCase(std::string v) {
  for (char& c : v) c = static_cast<char>(g_ascii_toupper(c));
  return v;
}

gboolean onCloseRequest(GtkWindow*, gpointer p) {
  std::unique_ptr<Prefs> pr(static_cast<Prefs*>(p));
  Settings& s = *pr->s;
  int in = selected(pr->inDev), out = selected(pr->outDev);
  s.inputDevice = in > 0 ? pr->inputs[in] : "";
  s.outputDevice = out > 0 ? pr->outputs[out] : "";
  s.inputChannel = selected(pr->inChan) - 1;
  s.outputChannel = selected(pr->outChan);

  s.rig.enabled = active(pr->rigEnabled);
  int m = selected(pr->rigModel);
  if (m >= 0 && m < static_cast<int>(pr->models.size())) s.rig.model = pr->models[m].model;
  s.rig.device = text(pr->rigDevice);
  if (int baud = parseSerialSpeed(text(pr->rigBaud)); baud >= 0) s.rig.baud = baud;
  static const char* ptts[] = {"RIG", "DTR", "RTS", "NONE"};
  s.rig.pttType = ptts[selected(pr->pttType)];
  s.rig.pttDevice = text(pr->pttDevice);
  s.rig.pollMs = static_cast<int>(value(pr->pollMs));
  s.manualDialHz = value(pr->manualDial) * 1000.0;
  s.rigFilterHz = static_cast<int>(value(pr->rigFilter));
  s.tx.monitorLevel = static_cast<float>(value(pr->monitorLevel) / 100.0);
  s.tx.cwIdAtEnd = active(pr->cwIdAtEnd);
  s.tx.cwIdText = text(pr->cwIdText);
  s.tx.cwIdWpm = value(pr->cwIdWpm);
  s.tx.cwIdToneHz = value(pr->cwIdTone);
  s.tx.tuneTimeoutSec = static_cast<int>(value(pr->tuneTimeout));
  s.clusterEnabled = active(pr->clEnabled);
  s.clusterHost = text(pr->clHost);
  s.clusterPort = static_cast<int>(value(pr->clPort));
  s.clusterLogin = text(pr->clLogin);
  s.clusterCommands = text(pr->clCommands);
  s.clusterRttyOnly = active(pr->clRttyOnly);
  s.clusterMaxAgeMin = static_cast<int>(value(pr->clMaxAge));
  s.bandMapThisBand = active(pr->clThisBand);
  s.lotwUpload = selected(pr->lotwUpload);
  s.tqslPath = text(pr->tqslPath);
  s.lotwLocation = text(pr->lotwLocation);
  s.qrzLogUpload = selected(pr->qrzLogUpload);
  s.qrzLogKey = text(pr->qrzLogKey);
  s.wavelogUpload = selected(pr->wavelogUpload);
  s.wavelogUrl = text(pr->wavelogUrl);
  s.wavelogStationId = static_cast<int>(value(pr->wavelogStation));
  s.wavelogKey = text(pr->wavelogKey);
  s.wrlUpload = selected(pr->wrlUpload);
  s.wrlKey = text(pr->wrlKey);
  s.wrlLogbook = text(pr->wrlLogbook);
  s.callbookProvider = selected(pr->cbProvider);
  s.callbookUser = text(pr->cbUser);
  s.callbookPass = text(pr->cbPass);
  s.callbookAutoFill = active(pr->cbAutoFill);
  for (size_t i = 0; i < pr->dec.size() && i < s.decoders.size(); ++i) {
    auto& d = s.decoders[i];
    const auto& r = pr->dec[i];
    if (r.enabled) d.enabled = active(r.enabled);
    if (r.show) d.show = active(r.show);
    if (r.votes) d.votes = active(r.votes);
    if (r.mode) d.mode = selected(r.mode);
    if (r.filterBits) d.filterBits = value(r.filterBits);
    if (r.window) d.window = selected(r.window);
    if (r.atcTau) d.atcTau = value(r.atcTau);
  }
  s.showVotePane = active(pr->showVote);
  s.votePaneAbove = active(pr->voteAbove);
  s.skimmerEnabled = active(pr->skimmer);
  s.skimmerStepHz = value(pr->skimmerStep);
  s.skimmerWaterfallCalls = active(pr->skimmerCalls);
  s.radioDecoderEnabled = active(pr->radioDec);
  s.radioDecoderDevice = text(pr->radioDecDevice);
  s.radioDecoderBaud = kRadioDecoderBauds[std::clamp(selected(pr->radioDecBaud), 0, kRadioDecoderBaudCount - 1)];

  s.rtty.baud = value(pr->baud);
  s.rtty.setTones(value(pr->mark), value(pr->space));
  s.rtty.stopBits = selected(pr->stopBits) == 0 ? 1.0 : selected(pr->stopBits) == 1 ? 1.5 : 2.0;
  s.rtty.variant = selected(pr->variant) == 0 ? BaudotVariant::ITA2 : BaudotVariant::USTTY;
  s.rtty.unshiftOnSpace = active(pr->uos);
  s.afcRangeHz = value(pr->afcRange);
  s.spectralAfc = active(pr->spectralAfc);
  s.adaptiveNotch = active(pr->adaptiveNotch);
  s.netTx = active(pr->netTx);
  s.followRigSideband = active(pr->followSideband);

  s.tx.method = static_cast<TxConfig::Method>(selected(pr->txMethod));
  s.tx.fskDevice = text(pr->fskDevice);
  s.tx.fskInvert = active(pr->fskInvert);
  s.tx.tinyfskPtt = active(pr->tinyfskPtt);
  s.tx.diddle = active(pr->diddle);
  s.tx.wrapColumn = static_cast<int>(value(pr->wrapColumn));
  s.tx.afskLevel = static_cast<float>(value(pr->afskLevel) / 100.0);
  s.tx.pttViaRig = active(pr->pttViaRig);
  static const char* modes[] = {"", "RTTY", "RTTYR", "LSB", "USB", "PKTLSB", "PKTUSB"};
  s.tx.txMode = modes[selected(pr->txMode)];
  s.tx.pskTxMode = modes[selected(pr->pskTxMode)];
  s.tx.pskPreamble = static_cast<int>(value(pr->pskPreamble));
  s.tx.pskPostamble = static_cast<int>(value(pr->pskPostamble));
  s.tx.pskLevel = static_cast<float>(value(pr->pskLevel) / 100.0);
  s.tx.oliviaEdgeTones = active(pr->oliviaEdgeTones);
  s.tx.cwMethod = selected(pr->cwMethod) == 1 ? TxConfig::CwMethod::Audio : selected(pr->cwMethod) == 2 ? TxConfig::CwMethod::WinKeyer : TxConfig::CwMethod::Rig;
  s.tx.cwKeyerDevice = text(pr->cwKeyerDevice);
  s.tx.cwWpm = value(pr->cwWpm);
  static const char* cwModes[] = {"", "CW", "CWR", "LSB", "USB", "PKTLSB", "PKTUSB"};
  s.tx.cwTxMode = cwModes[selected(pr->cwTxMode)];
  s.pskCarrierHz = value(pr->pskCarrier);
  s.pskAfcRangeHz = value(pr->pskAfcRange);
  s.oliviaSearchHz = value(pr->oliviaSearch);
  s.oliviaHoldBlocks = selected(pr->oliviaHold);
  s.cwToneHz = value(pr->cwTone);
  s.tx.ltrsPreamble = static_cast<int>(value(pr->preamble));
  s.tx.pttLeadMs = static_cast<int>(value(pr->pttLead));
  s.autoRx = active(pr->autoRx);
  s.autoRxDelaySec = value(pr->autoRxDelay);
  s.clearTxOnRx = active(pr->clearTxOnRx);
  s.txWordMode = active(pr->wordMode);
  s.autoCqIntervalSec = static_cast<int>(value(pr->autoCqInterval));
  s.autoCqMacro = static_cast<int>(value(pr->autoCqMacro));
  s.rxTimestamps = active(pr->rxTimestamps);
  s.rxLogToFile = active(pr->rxLogToFile);
  s.rxLogDir = text(pr->rxLogDir);
  if (pr->macroRows.size() >= 3) {
    std::vector<std::vector<MacroDef>*> sets = {&s.macros, &s.textMacros, &s.cwMacros};
    for (size_t set = 0; set < sets.size(); ++set) {
      auto& macros = *sets[set];
      for (size_t i = 0; i < macros.size() && i < pr->macroRows[set].labels.size() &&
                       i < pr->macroRows[set].texts.size(); ++i) {
        macros[i].label = text(pr->macroRows[set].labels[i]);
        macros[i].text = macroText(pr->macroRows[set].texts[i]);
      }
    }
  }
  s.rpcEnabled = active(pr->rpcEnabled);
  s.rpcBind = text(pr->rpcBind);
  s.rpcPort = static_cast<int>(value(pr->rpcPort));
  s.fllogEnabled = active(pr->fllogEnabled);
  s.fllogHost = text(pr->fllogHost);
  s.fllogPort = static_cast<int>(value(pr->fllogPort));
  s.xlogEnabled = active(pr->xlogEnabled);
  s.xlogHost = text(pr->xlogHost);
  s.xlogPort = static_cast<int>(value(pr->xlogPort));
  s.spotServerEnabled = active(pr->spotEnabled);
  s.spotServerCqOnly = active(pr->spotCqOnly);
  s.spotServerBind = text(pr->spotBind);
  s.spotServerPort = static_cast<int>(value(pr->spotPort));
  s.pskReporterEnabled = active(pr->pskrEnabled);

  s.myCall = text(pr->myCall);
  s.myName = text(pr->myName);
  s.myQth = text(pr->myQth);
  s.myGrid = text(pr->myGrid);
  s.scpPath = text(pr->scpPath);
  s.ctyPath = text(pr->ctyPath);
  s.logDbPath = text(pr->logPath);
  s.waterfallLoHz = value(pr->wfLo);
  s.waterfallHiHz = value(pr->wfHi);
  s.waterfallDirection = selected(pr->wfDir);
  s.scopeStyle = selected(pr->scopeStyle);
  s.fontSize = static_cast<int>(value(pr->fontSize));
  s.theme = selected(pr->theme);
  s.modemOnly = active(pr->modemOnly);
  s.sidebarLeft = active(pr->sidebarLeft);
  s.gtEnabled = active(pr->gtEnabled);
  s.gtHost = text(pr->gtHost);
  s.gtPort = static_cast<int>(value(pr->gtPort));
  s.gtSendDecodes = active(pr->gtDecodes);
  s.gtSendLogged = active(pr->gtLogged);
  s.gtAcceptReply = active(pr->gtReply);
  s.n1mmEnabled = active(pr->n1mmEnabled);
  s.n1mmHost = text(pr->n1mmHost);
  s.n1mmPort = static_cast<int>(value(pr->n1mmPort));
  s.n1mmSendContacts = active(pr->n1mmContacts);
  s.n1mmSendRadio = active(pr->n1mmRadio);
  s.not1mmXdotool = active(pr->not1mmXdotool);
  {
    // Another contest starts counting today, unless a date was typed with it: last year's
    // running of a contest has the same name.
    const std::string contest = upperCase(trimmed(text(pr->contestId)));
    std::string since = trimmed(text(pr->contestSince));
    if (contest != s.contestId && since == s.contestSince)
      since = contest.empty() ? "" : Logbook::nowUtc().substr(0, 10);
    s.contestId = contest;
    s.contestSince = since;
  }
  s.contestExchange = trimmed(text(pr->contestExchange));
  s.cabLocation = trimmed(text(pr->cabLocation));
  s.cabOperator = chosen(kCabOperators, pr->cabOperator);
  s.cabAssisted = active(pr->cabAssisted);
  s.cabBand = chosen(kCabBands, pr->cabBand);
  s.cabPower = chosen(kCabPowers, pr->cabPower);
  s.cabTransmitter = chosen(kCabTransmitters, pr->cabTransmitter);
  s.cabOverlay = trimmed(text(pr->cabOverlay));
  s.cabStation = trimmed(text(pr->cabStation));
  s.cabClub = trimmed(text(pr->cabClub));
  s.cabOperators = trimmed(text(pr->cabOperators));
  s.cabName = trimmed(text(pr->cabName));
  s.cabEmail = trimmed(text(pr->cabEmail));
  s.cabAddress = trimmed(text(pr->cabAddress));
  s.cabSoapbox = trimmed(text(pr->cabSoapbox));
  for (size_t i = 0; i < pr->bandRows.size() && i < s.bands.size(); ++i)
    s.bands[i].hz = value(pr->bandRows[i]) * 1000.0;
  for (size_t i = 0; i < pr->pskBandRows.size() && i < s.bands.size(); ++i)
    s.bands[i].pskHz = value(pr->pskBandRows[i]) * 1000.0;
  for (size_t i = 0; i < pr->oliviaBandRows.size() && i < s.bands.size(); ++i)
    s.bands[i].oliviaHz = value(pr->oliviaBandRows[i]) * 1000.0;
  for (size_t i = 0; i < pr->cwBandRows.size() && i < s.bands.size(); ++i)
    s.bands[i].cwHz = value(pr->cwBandRows[i]) * 1000.0;
  if (pr->onApply) pr->onApply();
  return FALSE;   // close the window
}

}  // namespace

void showPrefsDialog(GtkWidget* parent, Settings& s, std::function<void()> onApply) {
  auto* pr = new Prefs{};
  pr->s = &s;
  pr->onApply = std::move(onApply);
  GtkWidget* win = adw_window_new();
  std::string title = s.profile == Profiles::kDefault ? "Preferences" : "Preferences — " + s.profile;
  gtk_window_set_title(GTK_WINDOW(win), title.c_str());
  if (parent) gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(parent));
  gtk_window_set_modal(GTK_WINDOW(win), TRUE);
  gtk_window_set_default_size(GTK_WINDOW(win), 760, 720);
  GtkWidget* dlg = adw_view_stack_new();   // the pages
  GtkWidget* switcher = adw_view_switcher_new();
  adw_view_switcher_set_stack(ADW_VIEW_SWITCHER(switcher), ADW_VIEW_STACK(dlg));
  adw_view_switcher_set_policy(ADW_VIEW_SWITCHER(switcher), ADW_VIEW_SWITCHER_POLICY_NARROW);
  GtkWidget* header = adw_header_bar_new();
  adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), switcher);
  GtkWidget* view = adw_toolbar_view_new();
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), dlg);
  adw_window_set_content(ADW_WINDOW(win), view);
  // Escape closes it, as it closed the dialog.
  GtkEventController* keys = gtk_event_controller_key_new();
  g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, gpointer w) -> gboolean {
    if (key != GDK_KEY_Escape) return FALSE;
    gtk_window_close(GTK_WINDOW(w));
    return TRUE;
  }), win);
  gtk_widget_add_controller(win, keys);

  // --- Audio
  {
    GtkWidget* pg = page(dlg, "Audio", "audio-card-symbolic");
    GtkWidget* g = group(pg, "Sound card");
    std::vector<std::string> ins{"(default)"}, outs{"(default)"};
    int inSel = 0, outSel = 0;
    const auto devices = AudioEngine::listDevices();
    // The saved devices, found again even if the card number changed since (see findAudioDevice).
    const AudioDeviceInfo* inDev = findAudioDevice(devices, s.inputDevice, true);
    const AudioDeviceInfo* outDev = findAudioDevice(devices, s.outputDevice, false);
    pr->inputs.push_back("");
    pr->outputs.push_back("");
    for (const auto& d : devices) {
      if (d.maxInputs > 0) { ins.push_back(d.label(true)); pr->inputs.push_back(d.name); if (&d == inDev) inSel = static_cast<int>(ins.size()) - 1; }
      if (d.maxOutputs > 0) { outs.push_back(d.label(false)); pr->outputs.push_back(d.name); if (&d == outDev) outSel = static_cast<int>(outs.size()) - 1; }
    }
    // A saved device that isn't plugged in stays listed and selected, so closing Preferences
    // doesn't replace it with "(default)".
    if (!s.inputDevice.empty() && !inDev) {
      ins.push_back(s.inputDevice + " (not found)"); pr->inputs.push_back(s.inputDevice); inSel = static_cast<int>(ins.size()) - 1;
    }
    if (!s.outputDevice.empty() && !outDev) {
      outs.push_back(s.outputDevice + " (not found)"); pr->outputs.push_back(s.outputDevice); outSel = static_cast<int>(outs.size()) - 1;
    }
    pr->inDev = combo(g, "Input device", ins, inSel, true, true);
    pr->outDev = combo(g, "Output device", outs, outSel, true, true);
    // As many channels as the widest device has (an aggregate device of two stereo codecs has
    // four: the first codec's left and right, then the second's), and the saved one.
    int inMax = 2, outMax = 2;
    for (const auto& d : devices) { inMax = std::max(inMax, d.maxInputs); outMax = std::max(outMax, d.maxOutputs); }
    inMax = std::min(std::max(inMax, s.inputChannel + 1), 32);
    outMax = std::min(std::max(outMax, s.outputChannel + 1), 32);
    auto channelName = [](int c) {
      return "Channel " + std::to_string(c + 1) + (c == 0 ? " (left)" : c == 1 ? " (right)" : "");
    };
    std::vector<std::string> inChans{"Mix of left and right"}, outChans;
    for (int c = 0; c < inMax; ++c) inChans.push_back(channelName(c));
    for (int c = 0; c < outMax; ++c) outChans.push_back(channelName(c));
    pr->inChan = combo(g, "Input channel", inChans, s.inputChannel + 1);
    pr->outChan = combo(g, "Output channel", outChans, s.outputChannel);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->outChan), "The channel AFSK transmit audio and the monitor play on; the others are silent");
  }
  // --- Rig
  {
    GtkWidget* pg = page(dlg, "Rig", "network-wireless-symbolic");
    GtkWidget* g = group(pg, "Hamlib");
    pr->rigEnabled = toggle(g, "Enable rig control", s.rig.enabled);
    pr->models = RigControl::listModels();
    std::vector<std::string> names;
    int sel = 0;
    for (size_t i = 0; i < pr->models.size(); ++i) {
      const auto& m = pr->models[i];
      names.push_back(m.mfg + " " + m.name + "  (" + std::to_string(m.model) + ")");
      if (m.model == s.rig.model) sel = static_cast<int>(i);
    }
    pr->rigModel = combo(g, "Rig model", names, sel, true);
    pr->rigDevice = deviceEntry(g, "Device (serial port, or host:port for NET rigctl)", s.rig.device, true);
    pr->rigBaud = speedEntry(g, "Serial speed (bps, blank = rig default)", s.rig.baud);
    GtkWidget* g2 = group(pg, "PTT");
    static const char* ptts[] = {"RIG", "DTR", "RTS", "NONE"};
    int pttSel = 0;
    for (int i = 0; i < 4; ++i) if (s.rig.pttType == ptts[i]) pttSel = i;
    pr->pttType = combo(g2, "PTT method", {"CAT command", "Serial DTR", "Serial RTS", "None (VOX)"}, pttSel);
    pr->pttDevice = deviceEntry(g2, "PTT serial device (blank = rig device; a port of its own also works with NET rigctl)", s.rig.pttDevice);
    pr->pollMs = spin(g2, "Poll interval (ms)", 100, 5000, 50, s.rig.pollMs);
    GtkWidget* gf = group(pg, "Receiver filter");
    pr->rigFilter = spin(gf, "Filter width to select on connect (Hz, 0 = leave)", 0, 6000, 50, s.rigFilterHz);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->rigFilter), "The Filter and IF shift controls under the tuning scope change it while operating");
    GtkWidget* g3 = group(pg, "No rig");
    pr->manualDial = spin(g3, "Dial frequency without rig (kHz)", 100, 500000, 0.1, s.manualDialHz / 1000.0, 1);
  }
  // --- RTTY
  {
    GtkWidget* pg = page(dlg, "RTTY", "preferences-system-symbolic");
    GtkWidget* g = group(pg, "Signal");
    pr->baud = spin(g, "Baud rate", 20, 300, 0.05, s.rtty.baud, 2);
    std::vector<std::string> presetNames;
    for (const auto& tp : tonePresets()) presetNames.push_back(tp.name);
    pr->preset = combo(g, "Tone preset", presetNames, tonePresetIndex(s.rtty.markFreq, s.rtty.spaceFreq()));
    pr->mark = spin(g, "Mark tone (Hz)", 300, 5000, 5, s.rtty.markFreq);
    pr->space = spin(g, "Space tone (Hz)", 300, 5000, 5, s.rtty.spaceFreq());
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->mark), "Shift and polarity follow from the two tones. Default 2125 / 2295; tick Rev on the main window to swap");
    g_signal_connect(pr->preset, "notify::selected", G_CALLBACK(+[](GObject* row, GParamSpec*, gpointer p) {
      auto* pr = static_cast<Prefs*>(p);
      int i = static_cast<int>(adw_combo_row_get_selected(ADW_COMBO_ROW(row)));
      if (i <= 0 || pr->applyingPreset) return;
      pr->applyingPreset = true;
      adw_spin_row_set_value(ADW_SPIN_ROW(pr->mark), tonePresets()[i].mark);
      adw_spin_row_set_value(ADW_SPIN_ROW(pr->space), tonePresets()[i].space);
      pr->applyingPreset = false;
    }), pr);
    auto toCustom = +[](GObject*, GParamSpec*, gpointer p) {
      auto* pr = static_cast<Prefs*>(p);
      if (!pr->applyingPreset) adw_combo_row_set_selected(ADW_COMBO_ROW(pr->preset), 0);
    };
    g_signal_connect(pr->mark, "notify::value", G_CALLBACK(toCustom), pr);
    g_signal_connect(pr->space, "notify::value", G_CALLBACK(toCustom), pr);
    pr->followSideband = toggle(g, "Follow the rig's sideband", s.followRigSideband,
                                "Swap mark and space while the rig is in USB or PKTUSB, as Fldigi does. Rev is then only for a station that sends reversed. Needs rig control");
    pr->stopBits = combo(g, "Stop bits (TX)", {"1", "1.5", "2"}, s.rtty.stopBits >= 1.75 ? 2 : s.rtty.stopBits >= 1.25 ? 1 : 0);
    GtkWidget* g2 = group(pg, "Code");
    pr->variant = combo(g2, "Character set", {"ITA2", "US-TTY"}, s.rtty.variant == BaudotVariant::ITA2 ? 0 : 1);
    pr->uos = toggle(g2, "Unshift on space", s.rtty.unshiftOnSpace);
    GtkWidget* g3 = group(pg, "Decoder");
    pr->afcRange = spin(g3, "AFC range (±Hz)", 10, 300, 10, s.afcRangeHz);
    pr->spectralAfc = toggle(g3, "Experimental spectral AFC acquisition", s.spectralAfc,
                             "Find both RTTY tones within the AFC range before tracking. A nearby station may be selected");
    pr->adaptiveNotch = toggle(g3, "Experimental adaptive interference filter", s.adaptiveNotch,
                               "Suppress predictable carriers in RTTY, including the Skimmer. May also weaken the wanted signal");
    pr->netTx = toggle(g3, "Net: transmit on received tones", s.netTx);
    GtkWidget* g4 = group(pg, "PSK");
    pr->pskCarrier = spin(g4, "Carrier (Hz)", 200, 3800, 10, s.pskCarrierHz);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->pskCarrier), "Audio frequency of the cursor: the PSK carrier, or the middle of an Olivia signal. A click on the waterfall sets it as well");
    pr->pskAfcRange = spin(g4, "AFC range (±Hz)", 2, 100, 1, s.pskAfcRangeHz);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->pskAfcRange), "How far AFC follows a signal from where it was tuned. Narrow on a crowded band, so a stronger neighbor does not pull it away");
    GtkWidget* g5 = group(pg, "Olivia and Contestia");
    pr->oliviaSearch = spin(g5, "Search range (±Hz, 0 = a quarter of the bandwidth)", 0, 500, 5, s.oliviaSearchHz);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->oliviaSearch), "How far either side of the cursor a signal is looked for");
    pr->oliviaHold = combo(g5, "Hold text back until the signal is confirmed", {"Not at all", "By one block", "By two blocks"}, std::clamp(s.oliviaHoldBlocks, 0, 2));
    GtkWidget* g6 = group(pg, "CW");
    pr->cwTone = spin(g6, "Tone (Hz)", 200, 3800, 10, s.cwToneHz);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->cwTone), "Pitch of the station to read, and of the tone sent as audio; a click on the waterfall sets it as well. With the rig in CW, its pitch setting: a station heard on this tone is then logged on the dial frequency");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->oliviaHold), "Text appears a block or two later, and noise prints less. A block is 1 to 4 seconds");
  }
  // --- Decoders
  {
    GtkWidget* pg = page(dlg, "Decoders", "view-dual-symbolic");
    static const char* titles[] = {"A: matched filter", "B: matched filter", "Correlator (joint-timing character decoder)",
                                   "ML (keeps its timing through fades)", "codec2 FSK (comparison engine)"};
    pr->dec.resize(s.decoders.size());
    for (size_t i = 0; i < s.decoders.size() && i < 5; ++i) {
      const auto& d = s.decoders[i];
      GtkWidget* g = group(pg, titles[i]);
      const bool isCodec2 = i == static_cast<size_t>(kSlotCodec2);
      if (isCodec2 && !codec2Available()) {
        GtkWidget* note = gtk_label_new("This build has no libcodec2; the engine is not available.");
        gtk_widget_add_css_class(note, "dim-label");
        gtk_label_set_xalign(GTK_LABEL(note), 0.f);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), note);
        continue;
      }
      pr->dec[i].enabled = toggle(g, "Enabled", d.enabled);
      pr->dec[i].show = toggle(g, "Show its RX pane", d.show);
      pr->dec[i].votes = toggle(g, "Takes part in the best-guess vote", d.votes,
                                isCodec2 ? "codec2 decides about half a second after the others, which delays the merged pane" : nullptr);
      if (i < 2) {
        pr->dec[i].mode = combo(g, "Mode", {"Normal", "Selective (narrow, crowded band)", "Flutter (wide, fast ATC)", "Custom"}, d.mode);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->dec[i].mode), "Also switchable from the pane header; Custom uses the three values below");
        pr->dec[i].filterBits = spin(g, "Custom: matched filter length (bit periods)", 0.3, 2.0, 0.1, d.filterBits, 1);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->dec[i].filterBits), "Shorter = wider bandwidth, follows flutter; longer = narrower, rejects neighbors");
        pr->dec[i].window = combo(g, "Custom: filter window", {"Boxcar (true matched filter)", "Hann (better adjacent-signal rejection)"}, d.window);
        pr->dec[i].atcTau = spin(g, "Custom: ATC time constant (s)", 0.02, 3.0, 0.02, d.atcTau, 2);
      }
    }
    GtkWidget* gv = group(pg, "Best guess");
    pr->showVote = toggle(gv, "Show the merged best-guess pane", s.showVotePane,
                          "Each character is decided by a confidence-weighted vote of the engines; this pane also feeds GridTracker, XML-RPC and the session file");
    pr->voteAbove = toggle(gv, "Put it above the engine panes", s.votePaneAbove,
                           "Off: full width under the engine panes. On: above them");
    GtkWidget* gs = group(pg, "Skimmer");
    pr->skimmer = toggle(gs, "Decode the whole passband", s.skimmerEnabled,
                         "A decoder every step across the waterfall range; stations appear in the Skimmer list of the sidebar. Uses CPU");
    pr->skimmerStep = spin(gs, "Channel step (Hz)", 20, 200, 10, s.skimmerStepHz);
    pr->skimmerCalls = toggle(gs, "Callsigns on the waterfall", s.skimmerWaterfallCalls,
                              "Label each station at its signal, as WSJT-X does: green calling CQ, red calling you, grey worked. Click a label to tune to it");
    GtkWidget* gr = group(pg, "Radio's built-in decoder");
    pr->radioDec = toggle(gr, "Show what the radio decodes", s.radioDecoderEnabled,
                          "For radios that print their own RTTY decoder on a serial port, such as the second USB port of an Icom IC-7610 or IC-9700 set to RTTY Decode. It gets a pane of its own and does not take part in the best-guess vote");
    pr->radioDecDevice = deviceEntry(gr, "Serial device the radio prints on (may be the FSK or PTT port)", s.radioDecoderDevice);
    std::vector<std::string> bauds;
    int baudSel = 3;
    for (int i = 0; i < kRadioDecoderBaudCount; ++i) {
      bauds.push_back(std::to_string(kRadioDecoderBauds[i]));
      if (kRadioDecoderBauds[i] == s.radioDecoderBaud) baudSel = i;
    }
    pr->radioDecBaud = combo(gr, "Serial speed (the radio's Decode Baud Rate)", bauds, baudSel);
  }
  // --- Transmit
  {
    GtkWidget* pg = page(dlg, "Transmit", "media-record-symbolic");
    GtkWidget* g = group(pg, "Keying");
    pr->txMethod = combo(g, "Method", {"AFSK (audio)", "FSK via serial UART TXD", "FSK via DTR", "FSK via RTS", "CAT text (rig keyer, K3/K4/TS-890)", "TinyFSK (serial)"},
                         static_cast<int>(s.tx.method));
    pr->fskDevice = deviceEntry(g, "FSK serial device", s.tx.fskDevice);
    pr->fskInvert = toggle(g, "Invert FSK polarity (DTR/RTS)", s.tx.fskInvert);
    pr->tinyfskPtt = toggle(g, "Use TinyFSK hardware PTT (instead of CAT)", s.tx.tinyfskPtt);
    auto updateTinyFskPtt = [](Prefs* pp) {
      bool isTiny = static_cast<TxConfig::Method>(selected(pp->txMethod)) == TxConfig::Method::TinyFsk;
      gtk_widget_set_sensitive(pp->tinyfskPtt, isTiny);
    };
    updateTinyFskPtt(pr);
    g_signal_connect_swapped(pr->txMethod, "notify::selected", G_CALLBACK(+[](Prefs* pp) {
      bool isTiny = static_cast<TxConfig::Method>(selected(pp->txMethod)) == TxConfig::Method::TinyFsk;
      gtk_widget_set_sensitive(pp->tinyfskPtt, isTiny);
    }), pr);
    pr->diddle = toggle(g, "Diddle (send LTRS when idle)", s.tx.diddle);
    pr->wrapColumn = spin(g, "Wrap sent lines at column (0 = off)", 0, 80, 1, s.tx.wrapColumn);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->wrapColumn),
                                "RTTY: the first space after this many characters is sent as a new line. A teleprinter's page is 72 wide");
    pr->wordMode = toggle(g, "Word mode type-ahead", s.txWordMode, "Send typed text only after each space or Enter, so typos can be fixed");
    pr->afskLevel = spin(g, "AFSK level (%)", 1, 100, 1, s.tx.afskLevel * 100.0);
    GtkWidget* g2 = group(pg, "Sequencing");
    pr->pttViaRig = toggle(g2, "Key PTT through the rig", s.tx.pttViaRig,
                           "Off for VOX or external keying. A PTT line on a serial port of its own (Rig page) is keyed either way");
    static const char* modes[] = {"", "RTTY", "RTTYR", "LSB", "USB", "PKTLSB", "PKTUSB"};
    int modeSel = 0;
    for (int i = 0; i < 7; ++i) if (s.tx.txMode == modes[i]) modeSel = i;
    pr->txMode = combo(g2, "Rig mode on TX", {"(leave)", "RTTY", "RTTYR", "LSB", "USB", "PKTLSB", "PKTUSB"}, modeSel);
    pr->preamble = spin(g2, "LTRS preamble characters", 0, 10, 1, s.tx.ltrsPreamble);
    pr->pttLead = spin(g2, "PTT lead time (ms)", 0, 1000, 10, s.tx.pttLeadMs);
    // PSK, Olivia and Contestia go out as audio whatever the keying method above, at a level of their own.
    GtkWidget* gp = group(pg, "PSK, Olivia and Contestia");
    pr->pskLevel = spin(gp, "Audio level (%)", 1, 100, 1, s.tx.pskLevel * 100.0);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->pskLevel), "Apart from the AFSK level: these modes want no ALC action at all, which is less drive than RTTY takes");
    int pskModeSel = 0;
    for (int i = 0; i < 7; ++i) if (s.tx.pskTxMode == modes[i]) pskModeSel = i;
    pr->pskTxMode = combo(gp, "Rig mode on TX", {"(leave)", "RTTY", "RTTYR", "LSB", "USB", "PKTLSB", "PKTUSB"}, pskModeSel);
    pr->pskPreamble = spin(gp, "PSK preamble (phase reversals)", 8, 128, 1, s.tx.pskPreamble);
    pr->pskPostamble = spin(gp, "PSK postamble (symbols of steady carrier)", 8, 128, 1, s.tx.pskPostamble);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->pskPostamble), "Closes the squelch at the far end; 32 is what other programs send");
    pr->oliviaEdgeTones = toggle(gp, "Olivia: tones at the band edges before and after the text", s.tx.oliviaEdgeTones,
                                 "A second of the lowest and highest tone, by which the signal is tuned in by ear and by eye");
    GtkWidget* gc = group(pg, "CW");
    pr->cwMethod = combo(gc, "Keying", {"The rig's keyer (CAT)", "Audio tone", "K1EL WinKeyer"},
                         s.tx.cwMethod == TxConfig::CwMethod::Audio ? 1 : s.tx.cwMethod == TxConfig::CwMethod::WinKeyer ? 2 : 0);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->cwMethod), "The rig's keyer takes the text over CAT with the rig in CW, where it supports that. The audio tone is keyed at the cursor's pitch for a rig on a sideband, at the audio level above. A WinKeyer on a serial port keys the rig's key line, with the rig in CW");
    pr->cwKeyerDevice = deviceEntry(gc, "WinKeyer serial device", s.tx.cwKeyerDevice);
    pr->cwWpm = spin(gc, "Speed (WPM)", 5, 60, 1, s.tx.cwWpm);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->cwWpm), "With the rig's keyer or a WinKeyer, set on it as each transmission starts");
    static const char* cwModes[] = {"", "CW", "CWR", "LSB", "USB", "PKTLSB", "PKTUSB"};
    int cwModeSel = 0;
    for (int i = 0; i < 7; ++i) if (s.tx.cwTxMode == cwModes[i]) cwModeSel = i;
    pr->cwTxMode = combo(gc, "Rig mode on TX", {"(leave)", "CW", "CWR", "LSB", "USB", "PKTLSB", "PKTUSB"}, cwModeSel);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->cwTxMode), "CW for the rig's keyer or a WinKeyer; a sideband or data mode for the audio tone");
    GtkWidget* g3 = group(pg, "After transmitting");
    pr->autoRx = toggle(g3, "Auto RX", s.autoRx,
                        "Return to receive once the TX buffer has been empty for the delay below. Off: stay keyed and idle until RX is pressed");
    pr->autoRxDelay = spin(g3, "Auto RX delay (s)", 0.5, 30, 0.5, s.autoRxDelaySec, 1);
    pr->clearTxOnRx = toggle(g3, "Clear the TX pane on return to receive", s.clearTxOnRx);
    GtkWidget* g4 = group(pg, "Auto CQ");
    pr->autoCqInterval = spin(g4, "Pause between repeats (s)", 1, 120, 1, s.autoCqIntervalSec);
    pr->autoCqMacro = spin(g4, "Macro button to repeat (F1–F12)", 1, 12, 1, s.autoCqMacro);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->autoCqMacro), "Start/stop with the Auto CQ box in the control row; stops when a callsign is entered");
    GtkWidget* g5 = group(pg, "TX monitor");
    pr->monitorLevel = spin(g5, "Monitor level for FSK / CAT keying (%, 0 = off)", 0, 100, 5, s.tx.monitorLevel * 100.0);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->monitorLevel), "Plays an AFSK copy of the keyed text on the output device, which is free when the rig is keyed by FSK");
    GtkWidget* g6 = group(pg, "CW identifier");
    pr->cwIdAtEnd = toggle(g6, "Send CW ID at the end of every transmission", s.tx.cwIdAtEnd);
    pr->cwIdText = entry(g6, "ID text (blank = callsign)", s.tx.cwIdText);
    pr->cwIdWpm = spin(g6, "Speed (WPM)", 5, 40, 1, s.tx.cwIdWpm);
    pr->cwIdTone = spin(g6, "AFSK tone (Hz, 0 = mark tone)", 0, 3000, 25, s.tx.cwIdToneHz);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->cwIdTone), "With FSK or CAT keying the ID is sent by keying PTT, which carries the mark tone; also available from the menu and the &lt;CWID&gt; macro tag");
    GtkWidget* g7 = group(pg, "Tune");
    pr->tuneTimeout = spin(g7, "Tune time-out (s, 0 = until stopped)", 0, 120, 5, s.tx.tuneTimeoutSec);
  }
  // --- Station
  {
    GtkWidget* pg = page(dlg, "Station", "avatar-default-symbolic");
    GtkWidget* g = group(pg, "Operator");
    pr->myCall = entry(g, "Callsign", s.myCall);
    pr->myName = entry(g, "Name", s.myName);
    pr->myQth = entry(g, "QTH", s.myQth);
    pr->myGrid = entry(g, "Grid locator", s.myGrid);
    GtkWidget* g2 = group(pg, "Logging and display");
    pr->logPath = entry(g2, "Logbook database", s.logDbPath);
    pr->scpPath = entry(g2, "Super Check Partial file (MASTER.SCP)", s.scpPath);
    pr->ctyPath = entry(g2, "Country file (cty.dat from country-files.com)", s.ctyPath);
    pr->wfLo = spin(g2, "Waterfall low edge (Hz)", 0, 4000, 50, s.waterfallLoHz);
    pr->wfHi = spin(g2, "Waterfall high edge (Hz)", 500, 6000, 50, s.waterfallHiHz);
    pr->wfDir = combo(g2, "Waterfall direction",
                      {"Follow rig sideband (matches the rig's scope)", "Low audio on the left", "Low audio on the right"},
                      s.waterfallDirection);
    pr->scopeStyle = combo(g2, "RTTY tuning scope",
                           {"Oscilloscope (crossed bananas)", "Lines (the decoder's filters)"}, s.scopeStyle);
    pr->fontSize = spin(g2, "Text font size (px)", 8, 32, 1, s.fontSize);
    pr->rxTimestamps = toggle(g2, "Timestamps at the start of each received and sent line", s.rxTimestamps);
    pr->rxLogToFile = toggle(g2, "Save received and sent text to a daily session file", s.rxLogToFile);
    pr->rxLogDir = entry(g2, "Session file directory", s.rxLogDir);
    pr->modemOnly = toggle(g2, "Modem-only view", s.modemOnly,
                           "Hide the band buttons, macros and log row (Ctrl+M)");
    pr->sidebarLeft = toggle(g2, "Sidebar on the left", s.sidebarLeft,
                             "Put the band map and Skimmer sidebar on the left of the window instead of the right");
    pr->theme = combo(g2, "Appearance", {"Follow system", "Light", "Dark"}, s.theme);
    // Preview immediately while the dialog is open.
    g_signal_connect(pr->theme, "notify::selected", G_CALLBACK(+[](GObject* row, GParamSpec*, gpointer) {
      int i = static_cast<int>(adw_combo_row_get_selected(ADW_COMBO_ROW(row)));
      adw_style_manager_set_color_scheme(adw_style_manager_get_default(),
          i == 1 ? ADW_COLOR_SCHEME_FORCE_LIGHT : i == 2 ? ADW_COLOR_SCHEME_FORCE_DARK : ADW_COLOR_SCHEME_DEFAULT);
    }), nullptr);
  }

  // --- Macros
  {
    GtkWidget* pg = page(dlg, "Macros", "accessories-text-editor-symbolic");
    const std::vector<std::pair<const char*, const std::vector<MacroDef>*>> sets = {
        {"RTTY", &s.macros},
        {"PSK / Olivia / Contestia", &s.textMacros},
        {"CW", &s.cwMacros},
    };
    pr->macroRows.reserve(sets.size());
    for (const auto& [title, macros] : sets) {
      GtkWidget* g = group(pg, title);
      Prefs::MacroRows rows;
      rows.labels.reserve(macros->size());
      rows.texts.reserve(macros->size());
      for (size_t i = 0; i < macros->size(); ++i) {
        std::string key = "F" + std::to_string(i + 1);
        std::string labelTitle = key + " label";
        std::string textTitle = key + " text";
        rows.labels.push_back(entry(g, labelTitle.c_str(), (*macros)[i].label));
        rows.texts.push_back(macroTextRow(g, textTitle.c_str(), (*macros)[i].text));
      }
      pr->macroRows.push_back(std::move(rows));
      note(g, "Tags use <ANGLE_BRACKETS>, for example <TX>, <RX>, <MYCALL>, <CALL>, <RST>, <CNTR>, <XCHG>, <LOG> and <CWID>. Names are case-insensitive.");
    }
  }

  // --- DX cluster
  {
    GtkWidget* pg = page(dlg, "Cluster", "network-server-symbolic");
    GtkWidget* g = group(pg, "DX cluster (telnet)");
    pr->clEnabled = toggle(g, "Connect to a DX cluster", s.clusterEnabled, "Spots fill the band map; click one to QSY and take the call");
    pr->clHost = entry(g, "Host (for example dxc.nc7j.com, dxspider.co.uk, ve7cc.net)", s.clusterHost);
    pr->clPort = spin(g, "Port (DXSpider 7300, AR-Cluster 7373, CC Cluster 23)", 1, 65535, 1, s.clusterPort);
    pr->clLogin = entry(g, "Login callsign (blank = station callsign)", s.clusterLogin);
    // An entry row is not an action row and has no subtitle, so the example goes in the title.
    pr->clCommands = entry(g, "Commands after login, separated by ';' (for example set/filter doc/pass rtty ; sh/dx 20)", s.clusterCommands);
    GtkWidget* g2 = group(pg, "Band map");
    pr->clRttyOnly = toggle(g2, "Only spots of the mode in use", s.clusterRttyOnly, "RTTY or PSK: the comment mentions it, or no other mode is named and the frequency is where the mode is worked. Olivia and Contestia: the comment names them");
    pr->clThisBand = toggle(g2, "Current band only", s.bandMapThisBand);
    pr->clMaxAge = spin(g2, "Drop spots older than (min)", 5, 240, 5, s.clusterMaxAgeMin);
  }
  // --- Callbook
  {
    GtkWidget* pg = page(dlg, "Callbook", "contact-new-symbolic");
    GtkWidget* g = group(pg, "Callsign lookup");
    pr->cbProvider = combo(g, "Service", {"None", "QRZ.com XML (subscription)", "HamQTH (free account)"}, s.callbookProvider);
    if (!Callbook::available())
      adw_action_row_set_subtitle(ADW_ACTION_ROW(pr->cbProvider), "This build has no libcurl; lookups are disabled");
    pr->cbUser = entry(g, "Username", s.callbookUser);
    pr->cbPass = adw_password_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(pr->cbPass), "Password");
    gtk_editable_set_text(GTK_EDITABLE(pr->cbPass), s.callbookPass.c_str());
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), pr->cbPass);
    pr->cbAutoFill = toggle(g, "Fill Name, QTH and grid from the lookup", s.callbookAutoFill,
                            "Previous QSOs from the logbook are shown first; a lookup runs once a complete callsign is typed");
    const std::string where = secrets::available()
        ? std::string("The password is kept in ") + secrets::backendName() + ", not in the configuration file. Should none answer, it is "
              "stored in plain text in this configuration's file under ~/.config/gtty/profiles."
        : "The password is stored in plain text in this configuration's file under ~/.config/gtty/profiles.";
    GtkWidget* note = gtk_label_new(where.c_str());
    gtk_widget_add_css_class(note, "dim-label");
    gtk_widget_add_css_class(note, "caption");
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0.f);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(g), note);
  }
  // --- Online logs
  {
    GtkWidget* pg = page(dlg, "Online logs", "send-to-symbolic");
    const std::vector<std::string> when = {"Off", "Each QSO as it is logged", "Only on request"};
    GtkWidget* g = group(pg, "Logbook of The World (ARRL), through TQSL");
    pr->lotwUpload = combo(g, "Upload", when, s.lotwUpload);
    pr->lotwLocation = entry(g, "Station Location in TQSL (blank: the one TQSL has for your callsign)", s.lotwLocation);
    pr->tqslPath = entry(g, "TQSL program (name, or full path)", s.tqslPath);
    note(g, "On request: Upload QSOs in the window's menu, which also sends what an upload as logged could not deliver. "
            "gtty hands the QSOs to your own TQSL, which signs them with your callsign certificate and uploads them "
            "(tqsl -d -u -a compliant -x). TQSL must be installed and set up with a certificate and a Station Location; "
            "a certificate with a passphrase makes TQSL ask for it each time.");
    GtkWidget* g2 = group(pg, "QRZ.com logbook");
    pr->qrzLogUpload = combo(g2, "Upload", when, s.qrzLogUpload);
    pr->qrzLogKey = secretEntry(g2, "API key of the logbook (QRZ.com: Logbook → Settings)", s.qrzLogKey);
    note(g2, "Not the callbook password: each QRZ.com logbook has a key of its own. QRZ.com takes QSOs through it from subscribers.");
    GtkWidget* g3 = group(pg, "Wavelog");
    pr->wavelogUpload = combo(g3, "Upload", when, s.wavelogUpload);
    pr->wavelogUrl = entry(g3, "Address of your Wavelog (https://log.example.org)", s.wavelogUrl);
    pr->wavelogStation = spin(g3, "Station location ID", 1, 100000, 1, s.wavelogStationId);
    pr->wavelogKey = secretEntry(g3, "API token (wl2_…, scope qso:write) or read/write API key", s.wavelogKey);
    std::string tail = secrets::available()
        ? std::string("The keys are kept in ") + secrets::backendName() + ", not in the configuration file. Should none answer, they are "
              "stored in plain text in this configuration's file under ~/.config/gtty/profiles."
        : "The keys are stored in plain text in this configuration's file under ~/.config/gtty/profiles.";
    if (!httpAvailable()) tail = "This build has no libcurl: QRZ.com, Wavelog and World Radio League uploads are disabled. " + tail;
    note(g3, "A token that starts wl2_ goes to Wavelog's API v2 (Wavelog 3.1 and later), any other key to the older API. "
             "The station location's ID is the number shown in Wavelog under Station Setup.");
    GtkWidget* g4 = group(pg, "World Radio League");
    pr->wrlUpload = combo(g4, "Upload", when, s.wrlUpload);
    pr->wrlKey = secretEntry(g4, "API key (wrl_live_…; World Radio League: Integrations → Developer API)", s.wrlKey);
    pr->wrlLogbook = entry(g4, "Logbook: its name or ID (blank: your default logbook)", s.wrlLogbook);
    note(g4, "One key is for the whole account; World Radio League shows it once, when it is generated. With more than one "
             "logbook there, name the one the QSOs go to, or choose a default beside the key. " + tail);
  }
  // --- Contest
  {
    GtkWidget* pg = page(dlg, "Contest", "starred-symbolic");
    GtkWidget* g = group(pg, "Contest");
    pr->contestId = entry(g, "Contest: its Cabrillo name (blank: no contest)", s.contestId);
    {
      GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
      gtk_box_append(GTK_BOX(box), pickButton(pr->contestId, "", "No contest"));
      for (const ContestDef& c : contests())
        gtk_box_append(GTK_BOX(box), pickButton(pr->contestId, c.id, std::string(c.name) + "  (" + c.id + ")"));
      GtkWidget* pop = gtk_popover_new();
      gtk_popover_set_child(GTK_POPOVER(pop), box);
      addPickButton(pr->contestId, pop, "Contests gtty knows by name");
    }
    pr->contestExchange = entry(g, "Exchange you send (# is the serial number; blank: the serial number)", s.contestExchange);
    pr->contestSince = entry(g, "QSOs count from (UTC date, YYYY-MM-DD; blank: all of that name)", s.contestSince);
    std::string hints = "While a contest is set, each QSO you log carries its name, DUPE means worked in this contest on "
                        "this band, and Export Cabrillo in the window's menu writes its log. Any Cabrillo name works. "
                        "The date is set to today when you change the contest. The exchange:";
    for (const ContestDef& c : contests()) hints += std::string("\n") + c.name + ": " + c.hint;
    hints += "\nIn a macro, <XCHG> sends this exchange.";
    note(g, hints);
    GtkWidget* g2 = group(pg, "Cabrillo log");
    pr->cabLocation = entry(g2, "Location (ARRL or RAC section, state or province; DX)", s.cabLocation);
    pr->cabOperator = combo(g2, "Operator category", kCabOperators, indexIn(kCabOperators, s.cabOperator));
    pr->cabAssisted = toggle(g2, "Assisted", s.cabAssisted, "You used a DX cluster, a skimmer or other spotting help");
    pr->cabBand = combo(g2, "Band category", kCabBands, indexIn(kCabBands, s.cabBand));
    pr->cabPower = combo(g2, "Power category", kCabPowers, indexIn(kCabPowers, s.cabPower));
    pr->cabTransmitter = combo(g2, "Transmitters", kCabTransmitters, indexIn(kCabTransmitters, s.cabTransmitter));
    pr->cabOverlay = entry(g2, "Overlay (CLASSIC, ROOKIE, TB-WIRES; blank: none)", s.cabOverlay);
    pr->cabStation = entry(g2, "Station category (FIXED, PORTABLE; blank: left out)", s.cabStation);
    pr->cabClub = entry(g2, "Club", s.cabClub);
    pr->cabOperators = entry(g2, "Operators (callsigns, separated by spaces; blank: left out)", s.cabOperators);
    pr->cabName = entry(g2, "Name", s.cabName);
    pr->cabEmail = entry(g2, "E-mail", s.cabEmail);
    pr->cabAddress = entry(g2, "Address (lines separated by ;)", s.cabAddress);
    pr->cabSoapbox = entry(g2, "Soapbox (a comment for the sponsor)", s.cabSoapbox);
    note(g2, "The header of the log that Export Cabrillo writes. Which categories exist depends on the contest: "
             "read its rules. The callsign and grid locator are those under Station. With a country file (Preferences → Station) gtty puts its claimed score of "
             "CQ WW RTTY, CQ WPX RTTY and the ARRL RTTY Roundup in the log; the sponsor's checking decides the score.");
  }
  // --- Bands
  {
    GtkWidget* pg = page(dlg, "Bands", "view-list-symbolic");
    GtkWidget* g = group(pg, "Band button dial frequencies (kHz)");
    for (const auto& b : s.bands)
      pr->bandRows.push_back(spin(g, b.label.c_str(), 100, 500000, 0.5, b.hz / 1000.0, 1));
    GtkWidget* gpsk = group(pg, "In PSK (kHz, upper sideband)");
    for (const auto& b : s.bands)
      pr->pskBandRows.push_back(spin(gpsk, b.label.c_str(), 100, 500000, 0.5, b.pskHz / 1000.0, 1));
    GtkWidget* gol = group(pg, "In Olivia and Contestia (kHz, upper sideband, the signal 1500 Hz above)");
    for (const auto& b : s.bands)
      pr->oliviaBandRows.push_back(spin(gol, b.label.c_str(), 100, 500000, 0.5, b.oliviaHz / 1000.0, 1));
    GtkWidget* gcw = group(pg, "In CW (kHz)");
    for (const auto& b : s.bands)
      pr->cwBandRows.push_back(spin(gcw, b.label.c_str(), 100, 500000, 0.5, b.cwHz / 1000.0, 1));
  }
  // --- GridTracker
  {
    GtkWidget* pg = page(dlg, "Integration", "network-transmit-receive-symbolic");
    GtkWidget* g = group(pg, "WSJT-X UDP protocol (GridTracker2, JTAlert, log bridges)");
    pr->gtEnabled = toggle(g, "Enable", s.gtEnabled, "Sends heartbeat, status, decoded callsigns and logged QSOs");
    pr->gtHost = entry(g, "Host (127.0.0.1, or multicast 224.0.0.1)", s.gtHost);
    pr->gtPort = spin(g, "UDP port", 1, 65535, 1, s.gtPort);
    GtkWidget* g2 = group(pg, "What to exchange");
    pr->gtDecodes = toggle(g2, "Report decoded callsigns", s.gtSendDecodes, "Each callsign heard appears on the GridTracker map");
    pr->gtLogged = toggle(g2, "Report logged QSOs", s.gtSendLogged, "GridTracker can forward them to your online logs");
    pr->gtReply = toggle(g2, "Accept replies from GridTracker", s.gtAcceptReply, "Clicking a station in GridTracker fills the Call field");
    GtkWidget* gn = group(pg, "N1MM Logger+ UDP broadcasts (score boards, logbooks and displays that listen for N1MM)");
    pr->n1mmEnabled = toggle(gn, "Enable", s.n1mmEnabled, "gtty sends the packets N1MM Logger+ sends");
    pr->n1mmHost = entry(gn, "Host (127.0.0.1, or a subnet's broadcast address such as 192.168.1.255)", s.n1mmHost);
    pr->n1mmPort = spin(gn, "UDP port (N1MM default 12060)", 1, 65535, 1, s.n1mmPort);
    pr->n1mmContacts = toggle(gn, "Send logged QSOs", s.n1mmSendContacts, "A contactinfo packet for each QSO you log");
    pr->n1mmRadio = toggle(gn, "Send radio status", s.n1mmSendRadio,
                           "A RadioInfo packet when the frequency, the mode or transmit changes, and every 10 seconds");
    pr->not1mmXdotool = toggle(gn, "Send RX clicks to Not1MM (xdotool)", s.not1mmXdotool, "Types clicked callsigns and exchanges into the Not1MM window (X11 only)");
    GtkWidget* g3 = group(pg, "fldigi-compatible XML-RPC (CQRLOG, TLF, other loggers)");
    pr->rpcEnabled = toggle(g3, "Enable XML-RPC server", s.rpcEnabled, "Loggers that drive fldigi can drive gtty: text, TX/RX, frequency, log fields");
    pr->rpcBind = entry(g3, "Bind address", s.rpcBind);
    pr->rpcPort = spin(g3, "Port (fldigi default 7362)", 1, 65535, 1, s.rpcPort);
    GtkWidget* g4 = group(pg, "Logbook server (fllog, QLog)");
    pr->fllogEnabled = toggle(g4, "Send logged QSOs", s.fllogEnabled,
                              "Each QSO logged in gtty is handed over as fldigi hands it to fllog (XML-RPC log.add_record)");
    pr->fllogHost = entry(g4, "Host", s.fllogHost);
    pr->fllogPort = spin(g4, "Port (fllog and QLog: 8421)", 1, 65535, 1, s.fllogPort);
    GtkWidget* gx = group(pg, "Xlog");
    pr->xlogEnabled = toggle(gx, "Send logged QSOs", s.xlogEnabled,
                             "Each QSO logged in gtty is handed to Xlog as fldigi hands it over (Xlog remote data)");
    pr->xlogHost = entry(gx, "Host", s.xlogHost);
    pr->xlogPort = spin(gx, "Port (Xlog: 7311)", 1, 65535, 1, s.xlogPort);
    GtkWidget* g5 = group(pg, "Skimmer spot feed (telnet)");
    pr->spotEnabled = toggle(g5, "Serve skimmer spots", s.spotServerEnabled,
                             "Loggers connect as to a DX cluster and get a spot for every station the Skimmer identifies. Needs the Skimmer on");
    pr->spotCqOnly = toggle(g5, "Only stations calling CQ", s.spotServerCqOnly,
                            "What a band map wants, and what the Reverse Beacon Network spots: not the stations answering them");
    pr->spotBind = entry(g5, "Bind address", s.spotServerBind);
    pr->spotPort = spin(g5, "Port", 1, 65535, 1, s.spotServerPort);
    GtkWidget* g6 = group(pg, "PSK Reporter");
    pr->pskrEnabled = toggle(g6, "Report decoded stations", s.pskReporterEnabled,
                             "Stations the receiver and the Skimmer identify appear on pskreporter.info. Needs your callsign and grid");
  }

  g_signal_connect(win, "close-request", G_CALLBACK(onCloseRequest), pr);
  gtk_window_present(GTK_WINDOW(win));
}

}  // namespace gtty
