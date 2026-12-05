// Tuning indicator. RTTY: crossed ellipses, X = mark channel, Y = space channel.
// PSK: phase scope, one vector per symbol for the phase step from the symbol before; a
// signal tuned in stands upright (no reversal up, reversal down) and leans when it is off.
#pragma once
#include <gtk/gtk.h>

#include <deque>
#include <vector>

#include "core/modem/rtty_demodulator.h"

namespace gtty {

class XyScope {
 public:
  XyScope();
  GtkWidget* widget() const { return area_; }
  void addPoints(const std::vector<ScopePoint>& pts);
  enum class Mode { Xy, Phase };
  void setMode(Mode m);
  void setLevels(float mark, float space) { mark_ = mark; space_ = space; gtk_widget_queue_draw(area_); }

 private:
  static void draw(GtkDrawingArea*, cairo_t* cr, int w, int h, gpointer self);
  GtkWidget* area_;
  std::deque<ScopePoint> pts_;
  float mark_ = 0, space_ = 0;
  Mode mode_ = Mode::Xy;
  static constexpr size_t kMaxPoints = 600;
  static constexpr size_t kMaxVectors = 48;   // phase scope: about a second and a half of symbols
  static constexpr int kSize = 120;   // the eye's square, in px
};

}  // namespace gtty
