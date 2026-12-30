// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include <adwaita.h>

#include <clocale>
#include <cstdio>
#include <cstring>
#include <memory>

#include "core/version.h"
#include "main_window.h"

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#include <mmsystem.h>
#endif

namespace {
std::unique_ptr<gtty::MainWindow> g_window;

// GTK's startup calls setlocale(LC_ALL, ""), which in e.g. a German locale
// makes printf/strtod use ',' as the decimal separator. That breaks every
// machine-readable number we emit or parse (skimmer "DX de" spots, ADIF,
// XML-RPC doubles, cluster spots) and is inconsistent with the rig display.
// Keep translations/collation from the user's locale, but force C numerics.
//
// On macOS, GTK fills the application menu (the one named after the app, beside the Apple
// menu) itself, and binds its About, Settings and Quit items to the actions app.about,
// app.preferences and app.quit. An item whose action does not exist is greyed out, which is
// what those three were (issue #91). They hand over to the window's own actions; Quit closes
// the window as its close button does, so nothing is skipped on the way out.
void appAction(GSimpleAction* action, GVariant*, gpointer data) {
  GtkWindow* w = gtk_application_get_active_window(GTK_APPLICATION(data));
  if (!w) {
    GList* all = gtk_application_get_windows(GTK_APPLICATION(data));
    w = all ? GTK_WINDOW(all->data) : nullptr;
  }
  const char* name = g_action_get_name(G_ACTION(action));
  if (!std::strcmp(name, "quit")) {
    if (w) gtk_window_close(w);
    else g_application_quit(G_APPLICATION(data));
  } else if (w) {
    g_action_group_activate_action(G_ACTION_GROUP(w), !std::strcmp(name, "about") ? "about" : "prefs", nullptr);
  }
}

void startup(AdwApplication* app, gpointer) {
  std::setlocale(LC_NUMERIC, "C");
  for (const char* name : {"about", "preferences", "quit"}) {
    GSimpleAction* a = g_simple_action_new(name, nullptr);
    g_signal_connect(a, "activate", G_CALLBACK(appAction), app);
    g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(a));
    g_object_unref(a);
  }
#ifdef __APPLE__
  const char* quitKeys[] = {"<Meta>q", nullptr};
  const char* prefsKeys[] = {"<Meta>comma", nullptr};
  gtk_application_set_accels_for_action(GTK_APPLICATION(app), "app.quit", quitKeys);
  gtk_application_set_accels_for_action(GTK_APPLICATION(app), "app.preferences", prefsKeys);
#endif
}

void activate(AdwApplication* app, gpointer) {
  if (!g_window) g_window = std::make_unique<gtty::MainWindow>(app);
  g_window->present();
}
}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  // Built as a window program, so that no console opens behind the window; started from
  // a console all the same, --version and messages belong there (unless they were sent
  // somewhere already: `gtty --version > file`).
  const bool console = AttachConsole(ATTACH_PARENT_PROCESS);
  for (FILE* f : {stdout, stderr})
    if (console && (_fileno(f) < 0 || _get_osfhandle(_fileno(f)) < 0)) std::freopen("CONOUT$", "w", f);
  // Timers and sleeps in steps of a millisecond: Windows wakes sleepers every 15.6 ms
  // unless asked for better, which is most of an RTTY bit.
  timeBeginPeriod(1);
  // Under Wine, text laid out through its DirectWrite comes out with pieces of the
  // letters missing: have Pango use fontconfig and FreeType there, as it does on Linux.
  // Windows itself keeps its own text rendering.
  if (HMODULE ntdll = GetModuleHandleA("ntdll.dll"); ntdll && GetProcAddress(ntdll, "wine_get_version"))
    g_setenv("PANGOCAIRO_BACKEND", "fc", FALSE);
#endif
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--version")) { std::printf("gtty %s\n", gtty::version()); return 0; }
  }
  g_set_prgname("gtty");
  AdwApplication* app = adw_application_new("io.github.gtty", G_APPLICATION_NON_UNIQUE);
  g_signal_connect(app, "startup", G_CALLBACK(startup), nullptr);
  g_signal_connect(app, "activate", G_CALLBACK(activate), nullptr);
  int rc = g_application_run(G_APPLICATION(app), argc, argv);
  g_window.reset();
  g_object_unref(app);
  return rc;
}
