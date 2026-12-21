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
void startup(AdwApplication*, gpointer) { std::setlocale(LC_NUMERIC, "C"); }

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
