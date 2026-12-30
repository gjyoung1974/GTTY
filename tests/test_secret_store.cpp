// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// The keyring behind the callbook password: store, look up, change, clear.
// Talks to whatever keyring the session has, so it runs only when asked to
// (GTTY_TEST_KEYRING=1), best inside a session of its own with a keyring of its own. A
// D-Bus session alone is not enough: the daemon it starts still opens the keyring files
// in your data directory, so give it an empty one:
//   XDG_DATA_HOME=$(mktemp -d) dbus-run-session -- sh -c '
//     printf pw | gnome-keyring-daemon --unlock --components=secrets;
//     GTTY_TEST_KEYRING=1 build/tests/test_secret_store'
#include <cstdlib>
#include <functional>
#include <string>

#include "secret_store.h"
#include "check.h"

using namespace gtty;

int main() {
  if (!secrets::available()) { std::printf("SKIP: built without a keyring\n"); return 77; }
  if (!std::getenv("GTTY_TEST_KEYRING")) { std::printf("SKIP: set GTTY_TEST_KEYRING=1 to use this session's keyring\n"); return 77; }

  GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
  guint watchdog = g_timeout_add_seconds(20, +[](gpointer l) -> gboolean {
    std::fprintf(stderr, "no answer from the keyring\n");
    ++g_failures;
    g_main_loop_quit(static_cast<GMainLoop*>(l));
    return G_SOURCE_REMOVE;
  }, loop);
  const secrets::Key key{"hamqth", "gtty-test-user"}, other{"qrz", "gtty-test-user"};
  GCancellable* cancel = g_cancellable_new();

  // Not there to begin with; stored; read back; replaced; another service's is its own; cleared.
  secrets::clear(key);
  secrets::store(key, "first", cancel, [&](bool ok, const std::string& err) {
    if (!ok) std::fprintf(stderr, "store: %s\n", err.c_str());
    CHECK(ok);
    if (!ok) { g_main_loop_quit(loop); return; }
    secrets::lookup(key, cancel, [&](bool found, const std::string& pw, const std::string&) {
      CHECK(found);
      CHECK_EQ(pw, std::string("first"));
      secrets::store(key, "s\xc3\xa9" "cond <&> \"two\"", cancel, [&](bool ok2, const std::string&) {
        CHECK(ok2);
        secrets::lookup(key, cancel, [&](bool found2, const std::string& pw2, const std::string&) {
          CHECK(found2);
          CHECK_EQ(pw2, std::string("s\xc3\xa9" "cond <&> \"two\""));
          secrets::lookup(other, cancel, [&](bool found3, const std::string&, const std::string& err3) {
            CHECK(!found3);
            CHECK(err3.empty());   // answered, and has none: not an error
            secrets::clear(key);
            // clear is not waited for: ask until it has gone.
            static int tries = 0;
            static std::function<void()> again;
            again = [&] {
              secrets::lookup(key, cancel, [&](bool found4, const std::string&, const std::string&) {
                if (found4 && ++tries < 50) { g_timeout_add(50, +[](gpointer) -> gboolean { again(); return G_SOURCE_REMOVE; }, nullptr); return; }
                CHECK(!found4);
                // A cancelled request is never answered.
                GCancellable* gone = g_cancellable_new();
                g_cancellable_cancel(gone);
                secrets::lookup(key, gone, [&](bool, const std::string&, const std::string&) { CHECK(false); });
                g_object_unref(gone);
                g_timeout_add(300, +[](gpointer l) -> gboolean { g_main_loop_quit(static_cast<GMainLoop*>(l)); return G_SOURCE_REMOVE; }, loop);
              });
            };
            again();
          });
        });
      });
    });
  });
  g_main_loop_run(loop);
  g_source_remove(watchdog);
  g_object_unref(cancel);
  g_main_loop_unref(loop);
  TEST_MAIN_END();
}
