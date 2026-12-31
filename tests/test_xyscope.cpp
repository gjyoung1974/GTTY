// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Needs a display; skipped (exit 77) without one.
#include <gtk/gtk.h>

#include <cstring>
#include <utility>
#include <vector>

#include "xyscope.h"
#include "check.h"

using namespace gtty;

namespace {
void settle() {
  for (int i = 0; i < 50; ++i) {
    while (g_main_context_iteration(nullptr, FALSE)) {}
    g_usleep(2000);
  }
}

GtkWindow* detachedWindow() {
  GListModel* windows = gtk_window_get_toplevels();
  for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
    auto* window = GTK_WINDOW(g_list_model_get_item(windows, i));
    const char* title = gtk_window_get_title(window);
    if (title && std::strcmp(title, "gtty - Scope") == 0) return window;
    g_object_unref(window);
  }
  return nullptr;
}

bool detachedState(GAction* action) {
  GVariant* state = g_action_get_state(action);
  bool detached = g_variant_get_boolean(state);
  g_variant_unref(state);
  return detached;
}
}  // namespace

int main() {
  if (!gtk_init_check()) { std::printf("no display, skipped\n"); return 77; }
  XyScope scope;
  GtkWidget* mainWindow = gtk_window_new();
  gtk_window_set_child(GTK_WINDOW(mainWindow), scope.widget());
  gtk_window_present(GTK_WINDOW(mainWindow));
  settle();

  GtkWidget* stack = scope.widget();
  GAction* action = scope.detachAction();
  CHECK(!detachedState(action));
  CHECK_EQ(std::string(gtk_stack_get_visible_child_name(GTK_STACK(stack))), std::string("scope"));
  scope.addPoints({{-0.5f, 0.3f}, {0.4f, -0.2f}});
  settle();
  scope.setMode(XyScope::Mode::Phase);
  scope.addPoints({{0.1f, 0.8f}});
  g_action_activate(action, nullptr);
  settle();
  GtkWindow* detached = detachedWindow();
  CHECK(detached != nullptr);
  if (detached) {
    CHECK_EQ(std::string(gtk_stack_get_visible_child_name(GTK_STACK(stack))), std::string("detached"));
    CHECK(detachedState(action));
    GtkWidget* area = gtk_window_get_child(detached);
    CHECK(GTK_IS_DRAWING_AREA(area));
    CHECK(gtk_widget_get_width(area) >= 300);
    CHECK(gtk_widget_get_height(area) >= 300);
    CHECK(gtk_widget_get_tooltip_text(area) != nullptr);
    scope.setMode(XyScope::Mode::Tones);
    scope.setTones({0.1f, 0.8f, 0.2f}, 0);
    scope.setLevels(0.5f, 0.2f);
    CHECK(std::strstr(gtk_widget_get_tooltip_text(area), "Tones") != nullptr);
    settle();
    CHECK(gtk_window_get_resizable(detached));
    gtk_widget_allocate(GTK_WIDGET(detached), 480, 300, -1, nullptr);
    CHECK(gtk_widget_get_width(area) >= 450);
    CHECK(gtk_widget_get_height(area) >= 230);
    gtk_window_close(detached);
    CHECK_EQ(std::string(gtk_stack_get_visible_child_name(GTK_STACK(stack))), std::string("scope"));
    CHECK(!detachedState(action));
    g_object_unref(detached);
    settle();
  }
  CHECK_EQ(std::string(gtk_stack_get_visible_child_name(GTK_STACK(stack))), std::string("scope"));
  GtkWidget* embedded = gtk_stack_get_child_by_name(GTK_STACK(stack), "scope");
  CHECK(std::strstr(gtk_widget_get_tooltip_text(embedded), "Tones") != nullptr);
  CHECK(detachedWindow() == nullptr);

  g_action_activate(action, nullptr);
  settle();
  detached = detachedWindow();
  CHECK(detached != nullptr);
  if (detached) g_object_unref(detached);
  g_action_activate(action, nullptr);
  settle();
  CHECK(detachedWindow() == nullptr);
  CHECK_EQ(std::string(gtk_stack_get_visible_child_name(GTK_STACK(stack))), std::string("scope"));

  g_action_change_state(action, g_variant_new_boolean(TRUE));
  settle();
  CHECK(detachedState(action));
  g_action_change_state(action, g_variant_new_boolean(FALSE));
  CHECK(!detachedState(action));
  g_action_activate(action, nullptr);
  scope.closeDetached();
  CHECK(detachedWindow() == nullptr);
  CHECK(!detachedState(action));
  g_action_activate(action, nullptr);
  settle();
  // CW: the keying as a strip with the newest on the right, and the pointer for the
  // station's offset, green on the cursor and amber off it.
  {
    scope.setMode(XyScope::Mode::Keying);
    CHECK(std::strstr(gtk_widget_get_tooltip_text(embedded), "Keying") != nullptr);
    std::vector<ScopePoint> pts(100, ScopePoint{0.f, 0.f});
    for (int i = 0; i < 40; ++i) pts.push_back({0.f, 1.f});   // key down for the last 200 ms
    scope.addPoints(pts);
    auto shot = [&](double offsetHz, double wpm) {
      scope.setStation(offsetHz, 50, wpm);
      cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 120, 120);
      cairo_t* cr = cairo_create(surf);
      scope.render(cr, 120, 120);
      cairo_destroy(cr);
      cairo_surface_flush(surf);
      return surf;
    };
    // Green enough, and red not: the trace or the pointer on the cursor. Red and green: amber.
    auto pixel = [](cairo_surface_t* surf, int x, int y) {
      const unsigned char* p = cairo_image_surface_get_data(surf) + y * cairo_image_surface_get_stride(surf) + x * 4;
      return std::pair<int, int>(p[2], p[1]);   // red, green
    };
    auto green = [&](cairo_surface_t* s, int x, int y) { auto [r, g] = pixel(s, x, y); return g > 180 && r < 150; };
    auto amber = [&](cairo_surface_t* s, int x, int y) { auto [r, g] = pixel(s, x, y); return r > 200 && g > 120 && g < 220; };
    // 20 WPM: 56 dits are 3.36 s across 112 px, so 200 ms of key down is the last 6 or 7 px.
    cairo_surface_t* on = shot(3, 20);
    CHECK(green(on, 113, 40));
    CHECK(!green(on, 100, 40));
    CHECK(green(on, 60, 103));              // the pointer, in the middle
    cairo_surface_destroy(on);
    cairo_surface_t* off = shot(50, 20);
    CHECK(amber(off, 114, 103));            // at the right end
    CHECK(!green(off, 60, 103) && !amber(off, 60, 103));
    cairo_surface_destroy(off);
    // At half the speed the same key down is half as wide; without a station there is no pointer.
    cairo_surface_t* slow = shot(0, 0);
    CHECK(!green(slow, 60, 103));
    cairo_surface_destroy(slow);
    scope.setMode(XyScope::Mode::Xy);
  }
  gtk_window_destroy(GTK_WINDOW(mainWindow));
  settle();
  CHECK(detachedWindow() == nullptr);
  TEST_MAIN_END();
}
