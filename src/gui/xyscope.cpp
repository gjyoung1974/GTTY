#include "xyscope.h"

#include <algorithm>
#include <cmath>

namespace gtty {

XyScope::XyScope() {
  area_ = gtk_drawing_area_new();
  gtk_widget_set_size_request(area_, kSize, kSize);
  gtk_widget_set_halign(area_, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(area_, GTK_ALIGN_START);
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area_), draw, this, nullptr);
}

void XyScope::addPoints(const std::vector<ScopePoint>& pts) {
  for (const auto& p : pts) pts_.push_back(p);
  const size_t keep = mode_ == Mode::Phase ? kMaxVectors : kMaxPoints;
  while (pts_.size() > keep) pts_.pop_front();
  gtk_widget_queue_draw(area_);
}

void XyScope::setMode(Mode m) {
  if (m == mode_) return;
  mode_ = m;
  pts_.clear();
  tones_.clear();
  gtk_widget_set_tooltip_text(area_, m == Mode::Phase
      ? "Phase scope: a signal tuned in draws an upright line; a leaning one is off frequency, a fan is noise"
      : m == Mode::Tones
      ? "Tones: a signal tuned in fills the marked places, one for each tone. Bars between the marks or outside them: off frequency, or another number of tones or bandwidth"
      : nullptr);
  gtk_widget_queue_draw(area_);
}

void XyScope::setTones(const std::vector<float>& levels, int margin) {
  tones_ = levels;
  toneMargin_ = margin;
  gtk_widget_queue_draw(area_);
}

void XyScope::draw(GtkDrawingArea*, cairo_t* cr, int w, int h, gpointer p) {
  auto* self = static_cast<XyScope*>(p);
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
