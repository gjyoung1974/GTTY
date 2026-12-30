// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "log_dialog.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Minimal GObject row item holding a Qso for GtkColumnView / GListStore.
struct _GttyQsoRow {
  GObject parent_instance;
  gtty::Qso qso;
};

#define GTTY_TYPE_QSO_ROW (gtty_qso_row_get_type())
G_DECLARE_FINAL_TYPE(GttyQsoRow, gtty_qso_row, GTTY, QSO_ROW, GObject)
G_DEFINE_FINAL_TYPE(GttyQsoRow, gtty_qso_row, G_TYPE_OBJECT)

static void gtty_qso_row_finalize(GObject* obj) {
  GTTY_QSO_ROW(obj)->qso.~Qso();
  G_OBJECT_CLASS(gtty_qso_row_parent_class)->finalize(obj);
}

static void gtty_qso_row_class_init(GttyQsoRowClass* klass) {
  G_OBJECT_CLASS(klass)->finalize = gtty_qso_row_finalize;
}

static void gtty_qso_row_init(GttyQsoRow* self) {
  new (&self->qso) gtty::Qso();
}

static GttyQsoRow* gtty_qso_row_new(const gtty::Qso& q) {
  auto* row = GTTY_QSO_ROW(g_object_new(GTTY_TYPE_QSO_ROW, nullptr));
  row->qso = q;
  return row;
}

namespace gtty {

namespace {

constexpr int kMaxRows = 2000;

enum class Col {
  Time,
  Call,
  Freq,
  Band,
  Mode,
  RstS,
  RstR,
  ExchS,
  ExchR,
  Contest,
  Name,
  Grid,
  Comment,
};

struct LogDialogState {
  GtkWidget* window = nullptr;
  Logbook* log = nullptr;
  std::string dbPath;
  std::function<void()> onChanged;
  std::function<void(const std::string&)> onSwitchLogbook;

  GtkWidget* searchEntry = nullptr;
  GtkWidget* countLabel = nullptr;
  GtkWidget* colView = nullptr;
  GListStore* store = nullptr;
  GtkSingleSelection* selection = nullptr;

  GtkWidget* statusLabel = nullptr;
  GtkWidget* saveBtn = nullptr;
  GtkWidget* deleteBtn = nullptr;

  GtkWidget* timeEntry = nullptr;
  GtkWidget* callEntry = nullptr;
  GtkWidget* freqEntry = nullptr;
  GtkWidget* bandEntry = nullptr;
  GtkWidget* modeEntry = nullptr;
  GtkWidget* rstSEntry = nullptr;
  GtkWidget* rstREntry = nullptr;
  GtkWidget* exchSEntry = nullptr;
  GtkWidget* exchREntry = nullptr;
  GtkWidget* contestEntry = nullptr;
  GtkWidget* nameEntry = nullptr;
  GtkWidget* qthEntry = nullptr;
  GtkWidget* gridEntry = nullptr;
  GtkWidget* commentEntry = nullptr;

  int64_t selectedId = 0;
  Qso loaded;               // the QSO in the editor as the logbook has it
  bool filling = false;     // the editor is being filled, not typed in
  bool dirty = false;       // typed in since it was filled
  bool reloading = false;   // the list is being read again: the selection changing is not the operator's doing
  // Ends a file chooser that is still open when the window goes: its answer would come
  // to a state that is no longer there.
  GCancellable* cancel = g_cancellable_new();

  ~LogDialogState() {
    g_cancellable_cancel(cancel);
    g_object_unref(cancel);
  }
};

// The frequency as the list and the editor show it, in kHz.
std::string freqText(double hz) {
  if (hz <= 0) return "";
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.2f", hz / 1000.0);
  return buf;
}

std::string upperStr(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

std::string entryText(GtkWidget* w) {
  const char* s = gtk_editable_get_text(GTK_EDITABLE(w));
  return s ? s : "";
}

void setEntryText(GtkWidget* w, const std::string& s) {
  gtk_editable_set_text(GTK_EDITABLE(w), s.c_str());
}

void setEditorSensitive(LogDialogState* st, bool on) {
  GtkWidget* fields[] = {
      st->timeEntry, st->callEntry, st->freqEntry, st->bandEntry, st->modeEntry,
      st->rstSEntry, st->rstREntry, st->exchSEntry, st->exchREntry, st->contestEntry,
      st->nameEntry, st->qthEntry, st->gridEntry, st->commentEntry,
      st->saveBtn, st->deleteBtn,
  };
  for (GtkWidget* w : fields) gtk_widget_set_sensitive(w, on);
}

void populateEditor(LogDialogState* st, const Qso* q) {
  struct Filling {
    LogDialogState* st;
    explicit Filling(LogDialogState* s) : st(s) { st->filling = true; }
    ~Filling() { st->filling = false; st->dirty = false; }
  } filling(st);
  st->loaded = q ? *q : Qso{};
  if (!q) {
    st->selectedId = 0;
    setEditorSensitive(st, false);
    GtkWidget* fields[] = {
        st->timeEntry, st->callEntry, st->freqEntry, st->bandEntry, st->modeEntry,
        st->rstSEntry, st->rstREntry, st->exchSEntry, st->exchREntry, st->contestEntry,
        st->nameEntry, st->qthEntry, st->gridEntry, st->commentEntry,
    };
    for (GtkWidget* w : fields) setEntryText(w, "");
    return;
  }
  st->selectedId = q->id;
  setEditorSensitive(st, true);
  setEntryText(st->timeEntry, q->timeUtc);
  setEntryText(st->callEntry, q->call);
  setEntryText(st->freqEntry, freqText(q->freqHz));
  setEntryText(st->bandEntry, q->band);
  setEntryText(st->modeEntry, q->mode);
  setEntryText(st->rstSEntry, q->rstSent);
  setEntryText(st->rstREntry, q->rstRcvd);
  setEntryText(st->exchSEntry, q->exchSent);
  setEntryText(st->exchREntry, q->exchRcvd);
  setEntryText(st->contestEntry, q->contest);
  setEntryText(st->nameEntry, q->name);
  setEntryText(st->qthEntry, q->qth);
  setEntryText(st->gridEntry, q->grid);
  setEntryText(st->commentEntry, q->comment);
}

std::string cellText(const Qso& q, Col col) {
  switch (col) {
    case Col::Time: return q.timeUtc;
    case Col::Call: return q.call;
    case Col::Freq: return freqText(q.freqHz);
    case Col::Band: return q.band;
    case Col::Mode: return q.mode;
    case Col::RstS: return q.rstSent;
    case Col::RstR: return q.rstRcvd;
    case Col::ExchS: return q.exchSent;
    case Col::ExchR: return q.exchRcvd;
    case Col::Contest: return q.contest;
    case Col::Name: return q.name;
    case Col::Grid: return q.grid;
    case Col::Comment: return q.comment;
  }
  return "";
}

int compareStrNoCase(const std::string& a, const std::string& b) {
  int r = g_ascii_strcasecmp(a.c_str(), b.c_str());
  return r < 0 ? -1 : (r > 0 ? 1 : 0);
}

gint compareQsoCol(gconstpointer a, gconstpointer b, gpointer data) {
  const Qso& qa = GTTY_QSO_ROW(const_cast<gpointer>(a))->qso;
  const Qso& qb = GTTY_QSO_ROW(const_cast<gpointer>(b))->qso;
  Col col = static_cast<Col>(GPOINTER_TO_INT(data));
  if (col == Col::Freq) {
    if (qa.freqHz < qb.freqHz) return -1;
    if (qa.freqHz > qb.freqHz) return 1;
    return qa.id < qb.id ? -1 : (qa.id > qb.id ? 1 : 0);
  }
  if (col == Col::Time) {
    int r = std::strcmp(qa.timeUtc.c_str(), qb.timeUtc.c_str());
    if (r != 0) return r < 0 ? -1 : 1;
    return qa.id < qb.id ? -1 : (qa.id > qb.id ? 1 : 0);
  }
  int r = compareStrNoCase(cellText(qa, col), cellText(qb, col));
  if (r != 0) return r;
  return std::strcmp(qa.timeUtc.c_str(), qb.timeUtc.c_str());
}

void reloadList(LogDialogState* st) {
  const std::string query = entryText(st->searchEntry);
  std::vector<Qso> rows = st->log->search(query, kMaxRows);
  const int total = st->log->count();

  char countBuf[64];
  if (query.empty() && static_cast<int>(rows.size()) < total) {
    std::snprintf(countBuf, sizeof countBuf, "Showing %zu of %d", rows.size(), total);
  } else {
    std::snprintf(countBuf, sizeof countBuf, "%zu / %d QSOs", rows.size(), total);
  }
  gtk_label_set_text(GTK_LABEL(st->countLabel), countBuf);

  const int64_t wantId = st->selectedId;
  // A QSO logged in the main window reads the list again; what is being typed here stays.
  const bool keepEdits = st->dirty && wantId > 0;
  st->reloading = true;
  g_list_store_remove_all(st->store);
  for (const Qso& q : rows) {
    GttyQsoRow* item = gtty_qso_row_new(q);
    g_list_store_append(st->store, item);
    g_object_unref(item);
  }

  GListModel* sorted = gtk_single_selection_get_model(st->selection);
  guint n = g_list_model_get_n_items(sorted);
  guint selectIdx = GTK_INVALID_LIST_POSITION;
  if (wantId > 0) {
    for (guint i = 0; i < n; ++i) {
      auto* item = GTTY_QSO_ROW(g_list_model_get_item(sorted, i));
      const int64_t id = item->qso.id;
      g_object_unref(item);
      if (id == wantId) {
        selectIdx = i;
        break;
      }
    }
  }
  if (selectIdx == GTK_INVALID_LIST_POSITION && n > 0 && !keepEdits) selectIdx = 0;
  gtk_single_selection_set_selected(st->selection, selectIdx);
  st->reloading = false;
  // The QSO being edited may not be among the rows any more (the search, the row limit):
  // no row is selected then, and Save still goes to it by its id.
  if (keepEdits) return;
  if (selectIdx != GTK_INVALID_LIST_POSITION) {
    auto* item = GTTY_QSO_ROW(g_list_model_get_item(sorted, selectIdx));
    populateEditor(st, &item->qso);
    g_object_unref(item);
  } else {
    populateEditor(st, nullptr);
  }
}

void onSelectionChanged(GObject*, GParamSpec*, gpointer p) {
  auto* st = static_cast<LogDialogState*>(p);
  if (st->reloading) return;
  gpointer obj = gtk_single_selection_get_selected_item(st->selection);
  if (!obj) {
    populateEditor(st, nullptr);
    return;
  }
  populateEditor(st, &GTTY_QSO_ROW(obj)->qso);
  gtk_label_set_text(GTK_LABEL(st->statusLabel), "");
}

void onSaveClicked(GtkButton*, gpointer p) {
  auto* st = static_cast<LogDialogState*>(p);
  if (st->selectedId <= 0) return;

  Qso q = st->loaded;
  q.id = st->selectedId;
  q.timeUtc = entryText(st->timeEntry);
  q.call = upperStr(entryText(st->callEntry));
  // The editor shows the frequency to 10 Hz: one that was not typed over is kept as logged.
  const std::string freqStr = entryText(st->freqEntry);
  if (freqStr != freqText(st->loaded.freqHz)) q.freqHz = freqStr.empty() ? 0.0 : std::atof(freqStr.c_str()) * 1000.0;
  q.band = entryText(st->bandEntry);
  q.mode = upperStr(entryText(st->modeEntry));
  q.rstSent = entryText(st->rstSEntry);
  q.rstRcvd = entryText(st->rstREntry);
  q.exchSent = entryText(st->exchSEntry);
  q.exchRcvd = entryText(st->exchREntry);
  q.contest = upperStr(entryText(st->contestEntry));
  q.name = entryText(st->nameEntry);
  q.qth = entryText(st->qthEntry);
  q.grid = entryText(st->gridEntry);
  q.comment = entryText(st->commentEntry);

  if (q.call.empty() || q.timeUtc.empty()) {
    gtk_label_set_text(GTK_LABEL(st->statusLabel), "UTC Time and Callsign are required.");
    return;
  }
  // The exports, the uploads and the contest's start date all read the time by its form.
  if (!Logbook::isTimeUtc(q.timeUtc)) {
    gtk_label_set_text(GTK_LABEL(st->statusLabel), "UTC must be written YYYY-MM-DD HH:MM:SS.");
    return;
  }
  std::string err;
  if (!st->log->update(q, err)) {
    gtk_label_set_text(GTK_LABEL(st->statusLabel), ("Save failed: " + err).c_str());
    return;
  }
  gtk_label_set_text(GTK_LABEL(st->statusLabel), ("Saved " + q.call).c_str());
  st->dirty = false;
  reloadList(st);
  if (st->onChanged) st->onChanged();
}

void onDeleteClicked(GtkButton*, gpointer p) {
  auto* st = static_cast<LogDialogState*>(p);
  if (st->selectedId <= 0) return;
  // The QSO as the logbook has it, not as the editor may have been typed over.
  const std::string call = st->loaded.call;
  const std::string time = st->loaded.timeUtc;
  AdwDialog* alert = adw_alert_dialog_new(
      ("Delete QSO with " + (call.empty() ? std::string("station") : call) + "?").c_str(),
      ("This permanently removes the QSO logged at " + time + " UTC from the logbook.").c_str());
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(alert), "cancel", "_Cancel", "delete", "_Delete", nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(alert), "delete", ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(alert), "cancel");
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(alert), "cancel");
  // The QSO the question names: the list can be read again, and another row selected,
  // while the question is open.
  struct Ctx { LogDialogState* st; int64_t id; };
  auto* ctx = new Ctx{st, st->selectedId};
  g_signal_connect_data(alert, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* resp, gpointer data) {
    if (std::string(resp) != "delete") return;
    auto* c = static_cast<Ctx*>(data);
    LogDialogState* s = c->st;
    std::string err;
    if (!s->log->remove(c->id, err)) {
      gtk_label_set_text(GTK_LABEL(s->statusLabel), ("Delete failed: " + err).c_str());
      return;
    }
    if (s->selectedId == c->id) {
      s->selectedId = 0;
      s->dirty = false;
    }
    reloadList(s);
    gtk_label_set_text(GTK_LABEL(s->statusLabel), "QSO deleted");
    if (s->onChanged) s->onChanged();
  }), ctx, [](gpointer p, GClosure*) { delete static_cast<Ctx*>(p); }, static_cast<GConnectFlags>(0));
  adw_dialog_present(alert, st->window);
}

GtkColumnViewColumn* addColumn(GtkColumnView* view, const char* title, Col col,
                               int fixedWidth, bool rightAlign, bool expand = false) {
  GtkListItemFactory* factory = gtk_signal_list_item_factory_new();
  g_signal_connect(factory, "setup", G_CALLBACK(+[](GtkSignalListItemFactory*, GtkListItem* item, gpointer p) {
    bool alignRight = GPOINTER_TO_INT(p) != 0;
    GtkWidget* lbl = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(lbl), alignRight ? 1.f : 0.f);
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(lbl, "monospace");
    gtk_widget_set_margin_start(lbl, 6);
    gtk_widget_set_margin_end(lbl, 6);
    gtk_widget_set_margin_top(lbl, 2);
    gtk_widget_set_margin_bottom(lbl, 2);
    gtk_list_item_set_child(item, lbl);
  }), GINT_TO_POINTER(rightAlign ? 1 : 0));

  g_signal_connect(factory, "bind", G_CALLBACK(+[](GtkSignalListItemFactory*, GtkListItem* item, gpointer p) {
    Col c = static_cast<Col>(GPOINTER_TO_INT(p));
    auto* row = GTTY_QSO_ROW(gtk_list_item_get_item(item));
    GtkWidget* lbl = gtk_list_item_get_child(item);
    gtk_label_set_text(GTK_LABEL(lbl), cellText(row->qso, c).c_str());
  }), GINT_TO_POINTER(static_cast<int>(col)));

  GtkColumnViewColumn* column = gtk_column_view_column_new(title, factory);
  if (fixedWidth > 0) gtk_column_view_column_set_fixed_width(column, fixedWidth);
  gtk_column_view_column_set_resizable(column, TRUE);
  gtk_column_view_column_set_expand(column, expand ? TRUE : FALSE);

  GtkSorter* sorter = GTK_SORTER(gtk_custom_sorter_new(
      compareQsoCol, GINT_TO_POINTER(static_cast<int>(col)), nullptr));
  gtk_column_view_column_set_sorter(column, sorter);
  g_object_unref(sorter);

  gtk_column_view_append_column(view, column);
  g_object_unref(column);
  return column;
}

GtkWidget* addCompactField(GtkGrid* grid, int col, int row, const char* label,
                           int widthChars, LogDialogState* st, int colSpan = 1) {
  GtkWidget* lbl = gtk_label_new(label);
  gtk_label_set_xalign(GTK_LABEL(lbl), 1.f);
  gtk_widget_add_css_class(lbl, "dim-label");
  gtk_widget_add_css_class(lbl, "caption");
  gtk_grid_attach(grid, lbl, col * 2, row, 1, 1);
  GtkWidget* entry = gtk_entry_new();
  if (widthChars > 0) gtk_editable_set_width_chars(GTK_EDITABLE(entry), widthChars);
  gtk_widget_set_hexpand(entry, TRUE);
  g_signal_connect(entry, "activate", G_CALLBACK(+[](GtkEntry*, gpointer p) {
    onSaveClicked(nullptr, p);
  }), st);
  g_signal_connect(entry, "changed", G_CALLBACK(+[](GtkEditable*, gpointer p) {
    auto* s = static_cast<LogDialogState*>(p);
    if (!s->filling) s->dirty = true;
  }), st);
  gtk_grid_attach(grid, entry, col * 2 + 1, row, colSpan, 1);
  return entry;
}

void updateTitle(LogDialogState* st) {
  if (st->dbPath.empty()) {
    gtk_window_set_title(GTK_WINDOW(st->window), "Logbook");
    return;
  }
  gchar* base = g_path_get_basename(st->dbPath.c_str());
  gtk_window_set_title(GTK_WINDOW(st->window), (std::string("Logbook — ") + base).c_str());
  g_free(base);
}

void setInitialFolder(GtkFileDialog* d, const std::string& dbPath) {
  if (dbPath.empty()) return;
  gchar* dir = g_path_get_dirname(dbPath.c_str());
  GFile* folder = g_file_new_for_path(dir);
  gtk_file_dialog_set_initial_folder(d, folder);
  g_object_unref(folder);
  g_free(dir);
}

void onOpenLogbookClicked(GtkButton*, gpointer p) {
  auto* st = static_cast<LogDialogState*>(p);
  GtkFileDialog* d = gtk_file_dialog_new();
  gtk_file_dialog_set_title(d, "Open Logbook");
  setInitialFolder(d, st->dbPath);
  gtk_file_dialog_open(d, GTK_WINDOW(st->window), st->cancel, +[](GObject* src, GAsyncResult* res, gpointer data) {
    GError* err = nullptr;
    GFile* f = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, &err);
    if (!f) { if (err) g_error_free(err); return; }   // cancelled: `data` may be gone
    auto* s = static_cast<LogDialogState*>(data);
    gchar* path = g_file_get_path(f);
    if (path && s->onSwitchLogbook) s->onSwitchLogbook(path);
    g_free(path);
    g_object_unref(f);
  }, st);
}

void onNewLogbookClicked(GtkButton*, gpointer p) {
  auto* st = static_cast<LogDialogState*>(p);
  GtkFileDialog* d = gtk_file_dialog_new();
  gtk_file_dialog_set_title(d, "New Logbook");
  setInitialFolder(d, st->dbPath);
  gtk_file_dialog_set_initial_name(d, "contest.sqlite");
  gtk_file_dialog_save(d, GTK_WINDOW(st->window), st->cancel, +[](GObject* src, GAsyncResult* res, gpointer data) {
    GError* err = nullptr;
    GFile* f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);
    if (!f) { if (err) g_error_free(err); return; }   // cancelled: `data` may be gone
    auto* s = static_cast<LogDialogState*>(data);
    gchar* path = g_file_get_path(f);
    // A file that is there already is a logbook somebody kept: it is opened, never emptied.
    const bool existed = g_file_query_exists(f, nullptr);
    if (path && s->onSwitchLogbook) s->onSwitchLogbook(path);
    if (path && existed && s->dbPath == path)
      gtk_label_set_text(GTK_LABEL(s->statusLabel), "That logbook was there already: opened with the QSOs in it.");
    g_free(path);
    g_object_unref(f);
  }, st);
}

}  // namespace

GtkWidget* showLogDialog(GtkWidget* parent, Logbook& log, const std::string& dbPath,
                         std::function<void()> onChanged,
                         std::function<void(const std::string&)> onSwitchLogbook) {
  auto* st = new LogDialogState();
  st->log = &log;
  st->dbPath = dbPath;
  st->onChanged = std::move(onChanged);
  st->onSwitchLogbook = std::move(onSwitchLogbook);

  GtkWidget* win = adw_window_new();
  st->window = win;
  updateTitle(st);
  gtk_window_set_default_size(GTK_WINDOW(win), 1040, 620);
  if (parent) gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(parent));
  // It shows the main window's logbook and calls back into it: it does not outlive it.
  gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
  g_object_set_data_full(G_OBJECT(win), "log-dialog-state", st, +[](gpointer p) {
    delete static_cast<LogDialogState*>(p);
  });

  GtkWidget* toolbar = adw_toolbar_view_new();
  GtkWidget* header = adw_header_bar_new();
  st->searchEntry = gtk_search_entry_new();
  gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(st->searchEntry),
                                        "Search call, band, mode, contest, grid, comment…");
  gtk_widget_set_size_request(st->searchEntry, 320, -1);
  adw_header_bar_pack_start(ADW_HEADER_BAR(header), st->searchEntry);

  GtkWidget* openBtn = gtk_button_new_with_label("Open…");
  gtk_widget_set_tooltip_text(openBtn, "Switch to an existing logbook database");
  g_signal_connect(openBtn, "clicked", G_CALLBACK(onOpenLogbookClicked), st);
  adw_header_bar_pack_start(ADW_HEADER_BAR(header), openBtn);

  GtkWidget* newBtn = gtk_button_new_with_label("New…");
  gtk_widget_set_tooltip_text(newBtn, "Create a new separate logbook database (e.g. for a contest)");
  g_signal_connect(newBtn, "clicked", G_CALLBACK(onNewLogbookClicked), st);
  adw_header_bar_pack_start(ADW_HEADER_BAR(header), newBtn);

  st->countLabel = gtk_label_new("");
  gtk_widget_add_css_class(st->countLabel, "dim-label");
  gtk_widget_set_margin_end(st->countLabel, 8);
  adw_header_bar_pack_end(ADW_HEADER_BAR(header), st->countLabel);
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);

  GtkWidget* root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

  st->store = g_list_store_new(GTTY_TYPE_QSO_ROW);
  st->colView = gtk_column_view_new(nullptr);
  gtk_column_view_set_show_column_separators(GTK_COLUMN_VIEW(st->colView), TRUE);
  gtk_column_view_set_show_row_separators(GTK_COLUMN_VIEW(st->colView), TRUE);
  gtk_widget_add_css_class(st->colView, "data-table");

  GtkColumnViewColumn* timeCol = addColumn(GTK_COLUMN_VIEW(st->colView), "YYYY-MM-DD HH:MM:SS", Col::Time, 165, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Call", Col::Call, 105, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Freq", Col::Freq, 88, true);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Band", Col::Band, 58, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Mode", Col::Mode, 68, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Snt", Col::RstS, 50, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Rcv", Col::RstR, 50, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "SentNr", Col::ExchS, 70, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "RcvNr", Col::ExchR, 76, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Contest", Col::Contest, 110, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Name", Col::Name, 95, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Grid", Col::Grid, 68, false);
  addColumn(GTK_COLUMN_VIEW(st->colView), "Comment", Col::Comment, 140, false, true);

  GtkSortListModel* sortModel = gtk_sort_list_model_new(
      G_LIST_MODEL(st->store),
      GTK_SORTER(g_object_ref(gtk_column_view_get_sorter(GTK_COLUMN_VIEW(st->colView)))));
  st->selection = gtk_single_selection_new(G_LIST_MODEL(sortModel));
  gtk_single_selection_set_autoselect(st->selection, FALSE);
  gtk_column_view_set_model(GTK_COLUMN_VIEW(st->colView), GTK_SELECTION_MODEL(st->selection));
  gtk_column_view_sort_by_column(GTK_COLUMN_VIEW(st->colView), timeCol, GTK_SORT_DESCENDING);

  GtkWidget* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(scroll, TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), st->colView);
  gtk_box_append(GTK_BOX(root), scroll);

  // Compact bottom editor for the selected QSO (including Callsign).
  GtkWidget* editFrame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_margin_start(editFrame, 10);
  gtk_widget_set_margin_end(editFrame, 10);
  gtk_widget_set_margin_bottom(editFrame, 10);

  GtkWidget* grid = gtk_grid_new();
  gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
  gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
  st->timeEntry = addCompactField(GTK_GRID(grid), 0, 0, "UTC", 19, st);
  st->callEntry = addCompactField(GTK_GRID(grid), 1, 0, "Call", 10, st);
  st->freqEntry = addCompactField(GTK_GRID(grid), 2, 0, "Freq", 9, st);
  st->bandEntry = addCompactField(GTK_GRID(grid), 3, 0, "Band", 6, st);
  st->modeEntry = addCompactField(GTK_GRID(grid), 4, 0, "Mode", 7, st);

  st->rstSEntry = addCompactField(GTK_GRID(grid), 0, 1, "Snt", 5, st);
  st->rstREntry = addCompactField(GTK_GRID(grid), 1, 1, "Rcv", 5, st);
  st->exchSEntry = addCompactField(GTK_GRID(grid), 2, 1, "SentNr", 8, st);
  st->exchREntry = addCompactField(GTK_GRID(grid), 3, 1, "RcvNr", 8, st);
  st->contestEntry = addCompactField(GTK_GRID(grid), 4, 1, "Contest", 12, st);

  st->nameEntry = addCompactField(GTK_GRID(grid), 0, 2, "Name", 12, st);
  st->qthEntry = addCompactField(GTK_GRID(grid), 1, 2, "QTH", 12, st);
  st->gridEntry = addCompactField(GTK_GRID(grid), 2, 2, "Grid", 7, st);
  st->commentEntry = addCompactField(GTK_GRID(grid), 3, 2, "Comment", 20, st, 3);

  gtk_box_append(GTK_BOX(editFrame), grid);

  GtkWidget* btnRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  st->deleteBtn = gtk_button_new_with_label("Delete");
  gtk_widget_add_css_class(st->deleteBtn, "destructive-action");
  gtk_box_append(GTK_BOX(btnRow), st->deleteBtn);

  st->statusLabel = gtk_label_new("");
  gtk_widget_add_css_class(st->statusLabel, "caption");
  gtk_widget_add_css_class(st->statusLabel, "dim-label");
  gtk_widget_set_hexpand(st->statusLabel, TRUE);
  gtk_label_set_xalign(GTK_LABEL(st->statusLabel), 0.f);
  gtk_box_append(GTK_BOX(btnRow), st->statusLabel);

  st->saveBtn = gtk_button_new_with_label("Save");
  gtk_widget_add_css_class(st->saveBtn, "suggested-action");
  gtk_box_append(GTK_BOX(btnRow), st->saveBtn);
  gtk_box_append(GTK_BOX(editFrame), btnRow);

  gtk_box_append(GTK_BOX(root), editFrame);
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), root);
  adw_window_set_content(ADW_WINDOW(win), toolbar);

  g_signal_connect(st->searchEntry, "search-changed", G_CALLBACK(+[](GtkSearchEntry*, gpointer p) {
    reloadList(static_cast<LogDialogState*>(p));
  }), st);
  g_signal_connect(st->selection, "notify::selected-item", G_CALLBACK(onSelectionChanged), st);
  g_signal_connect(st->saveBtn, "clicked", G_CALLBACK(onSaveClicked), st);
  g_signal_connect(st->deleteBtn, "clicked", G_CALLBACK(onDeleteClicked), st);

  reloadList(st);
  gtk_window_present(GTK_WINDOW(win));
  return win;
}

void refreshLogDialog(GtkWidget* win, const std::string& dbPath) {
  if (!win) return;
  auto* st = static_cast<LogDialogState*>(g_object_get_data(G_OBJECT(win), "log-dialog-state"));
  if (!st) return;
  // Another logbook: the QSO in the editor is not in it, whatever was typed there.
  if (!dbPath.empty() && dbPath != st->dbPath) {
    st->dbPath = dbPath;
    st->selectedId = 0;
    st->dirty = false;
    updateTitle(st);
  }
  reloadList(st);
}

}  // namespace gtty
