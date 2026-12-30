// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#pragma once

#include <gtk/gtk.h>

#include <string>

namespace gtty {

struct RxWord {
  GtkTextIter start, end;
  std::string text;
  size_t offset;
};

inline bool rxWordAt(GtkTextView* view, double x, double y, RxWord& word) {
  int bx, by;
  gtk_text_view_window_to_buffer_coords(view, GTK_TEXT_WINDOW_WIDGET,
                                        static_cast<int>(x), static_cast<int>(y), &bx, &by);
  GtkTextIter it;
  if (!gtk_text_view_get_iter_at_location(view, &it, bx, by)) return false;
  auto isWordChar = [](gunichar c) { return g_unichar_isalnum(c) || c == '/'; };
  word.start = word.end = it;
  while (!gtk_text_iter_is_start(&word.start)) {
    GtkTextIter prev = word.start;
    gtk_text_iter_backward_char(&prev);
    if (!isWordChar(gtk_text_iter_get_char(&prev))) break;
    word.start = prev;
  }
  while (!gtk_text_iter_is_end(&word.end) && isWordChar(gtk_text_iter_get_char(&word.end)))
    gtk_text_iter_forward_char(&word.end);
  if (gtk_text_iter_equal(&word.start, &word.end)) return false;

  gchar* text = gtk_text_buffer_get_text(gtk_text_view_get_buffer(view), &word.start, &word.end, FALSE);
  word.text = text;
  g_free(text);

  GtkTextIter clicked;
  if (!gtk_text_view_get_iter_at_position(view, &clicked, nullptr, bx, by)) clicked = it;
  if (gtk_text_iter_compare(&clicked, &word.start) < 0) clicked = word.start;
  if (gtk_text_iter_compare(&clicked, &word.end) >= 0) {
    clicked = word.end;
    gtk_text_iter_backward_char(&clicked);
  }
  const auto chars = gtk_text_iter_get_offset(&clicked) - gtk_text_iter_get_offset(&word.start);
  word.offset = static_cast<size_t>(g_utf8_offset_to_pointer(word.text.c_str(), chars) - word.text.c_str());
  return true;
}

}  // namespace gtty
