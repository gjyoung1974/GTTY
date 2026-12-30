// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Needs a display; skipped (exit 77) without one.
#include <gtk/gtk.h>

#include <cstring>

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
  gtk_window_destroy(GTK_WINDOW(mainWindow));
  settle();
  CHECK(detachedWindow() == nullptr);
  TEST_MAIN_END();
}
