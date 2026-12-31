// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
#include "xyscope.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gtty {

XyScope::XyScope() {
  stack_ = gtk_stack_new();
  gtk_widget_set_halign(stack_, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(stack_, GTK_ALIGN_START);
  g_object_add_weak_pointer(G_OBJECT(stack_), reinterpret_cast<gpointer*>(&stack_));
  area_ = gtk_drawing_area_new();
  g_object_add_weak_pointer(G_OBJECT(area_), reinterpret_cast<gpointer*>(&area_));
  gtk_widget_set_size_request(area_, kSize, kSize);
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area_), draw, this, nullptr);
  gtk_stack_add_named(GTK_STACK(stack_), area_, "scope");
  GtkWidget* placeholder = gtk_label_new("Scope in\nseparate window");
  gtk_widget_add_css_class(placeholder, "caption");
  gtk_widget_set_tooltip_text(placeholder, "Double-click to bring the scope back");
  gtk_stack_add_named(GTK_STACK(stack_), placeholder, "detached");
  toggleOnDoubleClick(stack_);   // the scope, or the note in its place: back again
  detachAction_ = g_simple_action_new_stateful("detach-xy-scope", nullptr, g_variant_new_boolean(FALSE));
  g_signal_connect(detachAction_, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant*, gpointer p) {
    auto* self = static_cast<XyScope*>(p);
    self->setDetached(!self->detachedWindow_);
  }), this);
  g_signal_connect(detachAction_, "change-state", G_CALLBACK(+[](GSimpleAction*, GVariant* state, gpointer p) {
    static_cast<XyScope*>(p)->setDetached(g_variant_get_boolean(state));
  }), this);
}

XyScope::~XyScope() {
  closeDetached();
  g_signal_handlers_disconnect_by_data(detachAction_, this);
  g_object_unref(detachAction_);
  if (area_) {
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area_), nullptr, nullptr, nullptr);
    g_object_remove_weak_pointer(G_OBJECT(area_), reinterpret_cast<gpointer*>(&area_));
  }
  if (stack_) g_object_remove_weak_pointer(G_OBJECT(stack_), reinterpret_cast<gpointer*>(&stack_));
}

// A double click on the scope moves it to its own window, and one there or on the note
// left in the main window brings it back.
void XyScope::toggleOnDoubleClick(GtkWidget* w) {
  GtkGesture* click = gtk_gesture_click_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
  g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick*, int n, double, double, gpointer p) {
    if (n != 2) return;
    // Afterwards: closing the window destroys the widget this click came from.
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer action) -> gboolean {
      g_action_activate(G_ACTION(action), nullptr);
      return G_SOURCE_REMOVE;
    }, g_object_ref(static_cast<XyScope*>(p)->detachAction_), g_object_unref);
  }), this);
  gtk_widget_add_controller(w, GTK_EVENT_CONTROLLER(click));
}

void XyScope::setDetached(bool detached) {
  if (detached && !detachedWindow_) detach();
  else if (!detached && detachedWindow_) closeDetached();
}

void XyScope::detach() {
  GtkRoot* root = gtk_widget_get_root(stack_);
  if (!GTK_IS_WINDOW(root)) {
    g_warning("Cannot detach scope without a parent window");
    return;
  }
  detachedWindow_ = gtk_window_new();
  gtk_window_set_title(GTK_WINDOW(detachedWindow_), "gtty - Scope");
  gtk_window_set_default_size(GTK_WINDOW(detachedWindow_), 360, 360);
  gtk_window_set_transient_for(GTK_WINDOW(detachedWindow_), GTK_WINDOW(root));
  gtk_window_set_destroy_with_parent(GTK_WINDOW(detachedWindow_), TRUE);
  detachedArea_ = gtk_drawing_area_new();
  g_object_add_weak_pointer(G_OBJECT(detachedArea_), reinterpret_cast<gpointer*>(&detachedArea_));
  gtk_widget_set_size_request(detachedArea_, kSize, kSize);
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(detachedArea_), draw, this, nullptr);
  gtk_widget_set_tooltip_text(detachedArea_, gtk_widget_get_tooltip_text(area_));
  toggleOnDoubleClick(detachedArea_);
  gtk_window_set_child(GTK_WINDOW(detachedWindow_), detachedArea_);
  g_signal_connect(detachedWindow_, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer p) -> gboolean {
    static_cast<XyScope*>(p)->closeDetached();
    return TRUE;
  }), this);
  g_signal_connect(detachedWindow_, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer p) {
    static_cast<XyScope*>(p)->detachedDestroyed();
  }), this);
  gtk_stack_set_visible_child_name(GTK_STACK(stack_), "detached");
  g_simple_action_set_state(detachAction_, g_variant_new_boolean(TRUE));
  gtk_window_present(GTK_WINDOW(detachedWindow_));
}

void XyScope::detachedDestroyed() {
  detachedWindow_ = nullptr;
  if (detachedArea_) {
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(detachedArea_), nullptr, nullptr, nullptr);
    g_object_remove_weak_pointer(G_OBJECT(detachedArea_), reinterpret_cast<gpointer*>(&detachedArea_));
    detachedArea_ = nullptr;
  }
  if (stack_) gtk_stack_set_visible_child_name(GTK_STACK(stack_), "scope");
  g_simple_action_set_state(detachAction_, g_variant_new_boolean(FALSE));
  if (area_) gtk_widget_queue_draw(area_);
}

void XyScope::closeDetached() {
  if (!detachedWindow_) return;
  GtkWidget* window = detachedWindow_;
  g_signal_handlers_disconnect_by_data(window, this);
  detachedDestroyed();
  gtk_window_destroy(GTK_WINDOW(window));
}

void XyScope::queueDraw() {
  if (area_) gtk_widget_queue_draw(area_);
  if (detachedArea_) gtk_widget_queue_draw(detachedArea_);
}

// The glow dies away with time, whether or not samples come in.
void XyScope::fade(int64_t nowUs) {
  if (glow_.empty()) return;
  const double dt = (nowUs - glowAt_) * 1e-6;
  if (dt <= 0) return;
  glowAt_ = nowUs;
  const float k = static_cast<float>(std::exp(-dt / kPersistSec));
  for (float& v : glow_) v *= k;
}

void XyScope::addPoints(const std::vector<ScopePoint>& pts) {
  if (mode_ == Mode::Phase) {
    for (const auto& p : pts) pts_.push_back(p);
    while (pts_.size() > kMaxVectors) pts_.pop_front();
  } else if (mode_ == Mode::Keying) {
    for (const auto& p : pts) pts_.push_back(p);
    while (pts_.size() > kMaxKeying) pts_.pop_front();
  } else if (mode_ == Mode::Xy && style_ == Style::Lines) {
    for (const auto& p : pts) pts_.push_back(p);
    while (pts_.size() > kMaxPoints) pts_.pop_front();
  } else if (mode_ == Mode::Xy) {
    if (glow_.empty()) { glow_.assign(static_cast<size_t>(kGlow) * kGlow, 0.f); glowAt_ = g_get_monotonic_time(); }
    fade(g_get_monotonic_time());
    // The samples are too far apart in time to join with lines: the tones turn most of
    // the way round between two of them. Each one is where the beam was, so each lights
    // a spot, and the spots together are the outline the beam draws.
    const double mid = kGlow / 2.0, unit = kGlowUnit * kGlow;
    for (const auto& p : pts) {
      const double fx = mid + p.x * unit - 0.5, fy = mid - p.y * unit - 0.5;
      const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
      if (ix < 1 || iy < 1 || ix >= kGlow - 2 || iy >= kGlow - 2) continue;   // off the screen
      const float ax = static_cast<float>(fx - ix), ay = static_cast<float>(fy - iy);
      // A spot about two pixels across, placed between pixels where the sample falls.
      const float wx[4] = {0.5f * (1 - ax), 0.5f + 0.5f * (1 - ax), 0.5f + 0.5f * ax, 0.5f * ax};
      const float wy[4] = {0.5f * (1 - ay), 0.5f + 0.5f * (1 - ay), 0.5f + 0.5f * ay, 0.5f * ay};
      for (int j = 0; j < 4; ++j) {
        float* row = &glow_[static_cast<size_t>(iy - 1 + j) * kGlow + (ix - 1)];
        for (int i = 0; i < 4; ++i) row[i] += wx[i] * wy[j];
      }
    }
  }
  queueDraw();
}

void XyScope::setStyle(Style s) {
  if (s == style_) return;
  style_ = s;
  pts_.clear();
  glow_.clear();
  queueDraw();
}

void XyScope::setMode(Mode m) {
  if (m == mode_) return;
  mode_ = m;
  pts_.clear();
  glow_.clear();
  tones_.clear();
  const char* tooltip = m == Mode::Phase
      ? "Phase scope: a signal tuned in draws an upright line; a leaning one is off frequency, a fan is noise"
      : m == Mode::Keying
      ? "Keying of the station being read, the newest on the right: dits and dahs as blocks over the noise, about a word wide at its speed. "
        "The pointer below shows how far the station is off the cursor: green when it is on it"
      : m == Mode::Tones
      ? "Tones: a signal tuned in fills the marked places, one for each tone. Bars between the marks or outside them: off frequency, or another number of tones or bandwidth"
      : nullptr;
  gtk_widget_set_tooltip_text(area_, tooltip);
  if (detachedArea_) gtk_widget_set_tooltip_text(detachedArea_, tooltip);
  queueDraw();
}

void XyScope::setTones(const std::vector<float>& levels, int margin) {
  tones_ = levels;
  toneMargin_ = margin;
  queueDraw();
}

void XyScope::draw(GtkDrawingArea*, cairo_t* cr, int w, int h, gpointer p) {
  static_cast<XyScope*>(p)->render(cr, w, h);
}

// The tube: the glow in the green of a P31 phosphor, going to white where the beam stays,
// behind a graticule of eight divisions.
void XyScope::renderTube(cairo_t* cr, double x0, double y0, double side) {
  if (!glow_.empty()) {
    fade(g_get_monotonic_time());
    cairo_surface_t* img = cairo_image_surface_create(CAIRO_FORMAT_RGB24, kGlow, kGlow);
    cairo_surface_flush(img);
    unsigned char* data = cairo_image_surface_get_data(img);
    const int stride = cairo_image_surface_get_stride(img);
    for (int y = 0; y < kGlow; ++y) {
      auto* out = reinterpret_cast<uint32_t*>(data + static_cast<size_t>(y) * stride);
      const float* in = &glow_[static_cast<size_t>(y) * kGlow];
      for (int x = 0; x < kGlow; ++x) {
        const float v = 1.f - std::exp(-kGlowGain * in[x]);   // the phosphor saturates
        const float hot = v * v * v;
        const uint32_t r = static_cast<uint32_t>(255.f * std::min(1.f, 0.05f + 0.22f * v + 0.65f * hot));
        const uint32_t g = static_cast<uint32_t>(255.f * std::min(1.f, 0.08f + 0.92f * v));
        const uint32_t b = static_cast<uint32_t>(255.f * std::min(1.f, 0.05f + 0.30f * v + 0.55f * hot));
        out[x] = r << 16 | g << 8 | b;
      }
    }
    cairo_surface_mark_dirty(img);
    cairo_save(cr);
    cairo_translate(cr, x0, y0);
    cairo_scale(cr, side / kGlow, side / kGlow);
    cairo_set_source_surface(cr, img, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
    cairo_rectangle(cr, 0, 0, kGlow, kGlow);
    cairo_fill(cr);
    cairo_restore(cr);
    cairo_surface_destroy(img);
  }
  const double div = side / 8, cx = x0 + side / 2, cy = y0 + side / 2;
  cairo_set_line_width(cr, 1);
  cairo_set_source_rgba(cr, 0.35, 0.7, 0.4, 0.16);
  for (int i = 1; i < 8; ++i) {
    if (i == 4) continue;
    const double o = std::round(i * div) + 0.5;
    cairo_move_to(cr, x0 + o, y0); cairo_line_to(cr, x0 + o, y0 + side);
    cairo_move_to(cr, x0, y0 + o); cairo_line_to(cr, x0 + side, y0 + o);
  }
  cairo_stroke(cr);
  cairo_set_source_rgba(cr, 0.35, 0.7, 0.4, 0.38);
  const double ax = std::round(cx) + 0.5, ay = std::round(cy) + 0.5;
  cairo_move_to(cr, ax, y0); cairo_line_to(cr, ax, y0 + side);
  cairo_move_to(cr, x0, ay); cairo_line_to(cr, x0 + side, ay);
  if (div >= 20) {   // five ticks to a division on the two axes, where there is room
    for (int i = 1; i < 40; ++i) {
      if (i % 5 == 0) continue;
      const double o = std::round(i * div / 5) + 0.5;
      cairo_move_to(cr, x0 + o, ay - 2); cairo_line_to(cr, x0 + o, ay + 2);
      cairo_move_to(cr, ax - 2, y0 + o); cairo_line_to(cr, ax + 2, y0 + o);
    }
  }
  cairo_stroke(cr);
}

void XyScope::render(cairo_t* cr, int w, int h) {
  XyScope* self = this;
  int s = std::min(w, h);
  double cx = w / 2.0, cy = h / 2.0, r = s / 2.0 - 2;
  cairo_set_source_rgb(cr, 0.05, 0.08, 0.05);
  cairo_rectangle(cr, 0, 0, w, h);
  cairo_fill(cr);
  if (self->mode_ == Mode::Tones) {
    const int n = static_cast<int>(self->tones_.size());
    const double top = 6, bottom = h - 14, left = 4, step = n > 0 ? (w - 2.0 * left) / n : 0;
    for (int i = 0; i < n; ++i) {
      const bool tone = i % 2 == 0 && i >= 2 * self->toneMargin_ && i < n - 2 * self->toneMargin_;
      const double x = left + i * step, v = std::clamp(self->tones_[i], 0.f, 1.f);
      if (tone) {   // where a tone belongs
        cairo_set_source_rgba(cr, 0.3, 0.6, 0.3, 0.35);
        cairo_rectangle(cr, x, top, std::max(1.0, step - 1), bottom - top);
        cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.4, 1.0, 0.4, 0.95);
      } else {
        cairo_set_source_rgba(cr, 1.0, 0.7, 0.2, 0.95);
      }
      cairo_rectangle(cr, x, bottom - v * (bottom - top), std::max(1.0, step - 1), v * (bottom - top));
      cairo_fill(cr);
    }
    cairo_set_source_rgba(cr, 1, 0.3, 0.3, 0.9);
    cairo_rectangle(cr, 4, h - 8, (w - 8) * std::clamp(self->mark_, 0.f, 1.f), 3);
    cairo_fill(cr);
    return;
  }
  if (self->mode_ == Mode::Keying) {
    const double left = 4, right = w - 4, top = 6, bottom = h - 30, width = right - left;
    // The strip: a word and its gap at the station's speed, 20 WPM while there is none.
    const double spanSec = kKeyingDits * 1.2 / (self->cwWpm_ > 0 ? self->cwWpm_ : 20.0);
    const double pxPerPoint = width * kKeyingPointSec / spanSec;
    cairo_set_source_rgba(cr, 0.3, 0.6, 0.3, 0.5);
    cairo_set_line_width(cr, 1);
    cairo_move_to(cr, left, bottom + 0.5);
    cairo_line_to(cr, right, bottom + 0.5);
    cairo_stroke(cr);
    if (!self->pts_.empty()) {
      // Filled under the envelope, the newest point at the right edge.
      cairo_move_to(cr, right, bottom);
      double x = right;
      for (auto it = self->pts_.rbegin(); it != self->pts_.rend() && x >= left; ++it, x -= pxPerPoint)
        cairo_line_to(cr, x, bottom - std::clamp(it->y, 0.f, 1.f) * (bottom - top));
      cairo_line_to(cr, std::max(x + pxPerPoint, left), bottom);
      cairo_close_path(cr);
      cairo_set_source_rgba(cr, 0.4, 1.0, 0.4, 0.9);
      cairo_fill(cr);
    }
    // How far the station is off the cursor.
    const double ty = h - 20, mid = (left + right) / 2;
    cairo_set_source_rgba(cr, 0.3, 0.6, 0.3, 0.6);
    cairo_move_to(cr, left, ty + 0.5);
    cairo_line_to(cr, right, ty + 0.5);
    cairo_move_to(cr, mid + 0.5, ty - 4);
    cairo_line_to(cr, mid + 0.5, ty + 5);
    cairo_stroke(cr);
    if (self->cwWpm_ > 0 && self->cwRangeHz_ > 0) {
      const double off = std::clamp(self->cwOffsetHz_ / self->cwRangeHz_, -1.0, 1.0);
      const bool on = std::fabs(self->cwOffsetHz_) <= 10.0;
      if (on) cairo_set_source_rgba(cr, 0.4, 1.0, 0.4, 0.95);
      else cairo_set_source_rgba(cr, 1.0, 0.7, 0.2, 0.95);
      const double px = mid + off * width / 2;
      cairo_move_to(cr, px, ty - 4);
      cairo_line_to(cr, px + 4, ty + 5);
      cairo_line_to(cr, px - 4, ty + 5);
      cairo_close_path(cr);
      cairo_fill(cr);
    }
    cairo_set_source_rgba(cr, 1, 0.3, 0.3, 0.9);   // the station's signal to noise along the bottom
    cairo_rectangle(cr, 4, h - 8, (w - 8) * std::clamp(self->mark_, 0.f, 1.f), 3);
    cairo_fill(cr);
    return;
  }
  if (self->mode_ == Mode::Xy && self->style_ == Style::Tube) {
    self->renderTube(cr, cx - s / 2.0, cy - s / 2.0, s);
    const double bw = w - 8;   // mark / space level bars along the bottom
    cairo_set_source_rgba(cr, 1, 0.3, 0.3, 0.9);
    cairo_rectangle(cr, 4, h - 8, bw * std::clamp(self->mark_, 0.f, 1.f), 3);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 0.3, 0.6, 1, 0.9);
    cairo_rectangle(cr, 4, h - 4, bw * std::clamp(self->space_, 0.f, 1.f), 3);
    cairo_fill(cr);
    return;
  }
  // graticule
  cairo_set_source_rgba(cr, 0.3, 0.6, 0.3, 0.5);
  cairo_set_line_width(cr, 1);
  cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
  cairo_stroke(cr);
  cairo_move_to(cr, cx - r, cy); cairo_line_to(cr, cx + r, cy);
  cairo_move_to(cr, cx, cy - r); cairo_line_to(cr, cx, cy + r);
  cairo_stroke(cr);
  // trace with fading persistence
  size_t n = self->pts_.size();
  if (self->mode_ == Mode::Phase) {
    cairo_set_line_width(cr, 1.5);
    size_t i = 0;
    for (const auto& pt : self->pts_) {
      double a = 0.1 + 0.9 * (static_cast<double>(++i) / n);
      cairo_set_source_rgba(cr, 0.4, 1.0, 0.4, a);
      cairo_move_to(cr, cx, cy);
      cairo_line_to(cr, cx + std::clamp(pt.x, -1.f, 1.f) * r, cy - std::clamp(pt.y, -1.f, 1.f) * r);
      cairo_stroke(cr);
    }
  } else if (n > 1) {
    cairo_set_line_width(cr, 1.2);
    size_t i = 0;
    for (auto it = self->pts_.begin(); std::next(it) != self->pts_.end(); ++it, ++i) {
      double a = 0.15 + 0.85 * (static_cast<double>(i) / n);
      cairo_set_source_rgba(cr, 0.4, 1.0, 0.4, a);
      auto nx = std::next(it);
      cairo_move_to(cr, cx + std::clamp(it->x, -1.2f, 1.2f) * r, cy - std::clamp(it->y, -1.2f, 1.2f) * r);
      cairo_line_to(cr, cx + std::clamp(nx->x, -1.2f, 1.2f) * r, cy - std::clamp(nx->y, -1.2f, 1.2f) * r);
      cairo_stroke(cr);
    }
  }
  // mark / space level bars along the bottom
  double bw = w - 8;
  cairo_set_source_rgba(cr, 1, 0.3, 0.3, 0.9);
  cairo_rectangle(cr, 4, h - 8, bw * std::clamp(self->mark_, 0.f, 1.f), 3);
  cairo_fill(cr);
  if (self->mode_ == Mode::Phase) return;   // one signal level, no second channel
  cairo_set_source_rgba(cr, 0.3, 0.6, 1, 0.9);
  cairo_rectangle(cr, 4, h - 4, bw * std::clamp(self->space_, 0.f, 1.f), 3);
  cairo_fill(cr);
}

}  // namespace gtty
