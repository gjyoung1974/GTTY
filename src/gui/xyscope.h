// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// Tuning indicator. RTTY: crossed ellipses, X = mark channel, Y = space channel, drawn
// as an oscilloscope tube does: each sample lights the screen where the beam is and the
// glow dies away, so the ellipses are bright outlines and noise is a dim cloud.
// PSK: phase scope, one vector per symbol for the phase step from the symbol before; a
// signal tuned in stands upright (no reversal up, reversal down) and leans when it is off.
// Olivia: a bar for each tone and for the places between and beside them; a signal tuned
// in fills the marked places and no others.
// CW: the keying of the station being read as a strip running right to left, a word or so
// wide at its speed, and under it a pointer for how far the station is off the cursor.
#pragma once
#include <gtk/gtk.h>

#include <deque>
#include <vector>

#include "core/modem/rtty_demodulator.h"

namespace gtty {

class XyScope {
 public:
  XyScope();
  ~XyScope();
  XyScope(const XyScope&) = delete;
  XyScope& operator=(const XyScope&) = delete;
  GtkWidget* widget() const { return stack_; }
  GAction* detachAction() const { return G_ACTION(detachAction_); }
  void closeDetached();
  void addPoints(const std::vector<ScopePoint>& pts);
  enum class Mode { Xy, Phase, Tones, Keying };
  void setMode(Mode m);
  // How the RTTY display is drawn. Tube: an oscilloscope screen, lit where the samples
  // fall (for the receiver's ScopeTube). Lines: the samples joined, newest brightest (for
  // a decoder's own filters).
  enum class Style { Tube, Lines };
  void setStyle(Style s);
  // Tones (Olivia): the level at every half tone spacing, `margin` tone spacings beyond the
  // band either side; entry 2 * (margin + k) is tone k (OliviaDemod::toneLevels).
  void setTones(const std::vector<float>& levels, int margin);
  void setLevels(float mark, float space) { mark_ = mark; space_ = space; queueDraw(); }
  // Keying (CW): the station being read is `offsetHz` off the cursor, of `rangeHz` either
  // side that it may be, and sends at `wpm` (0 = there is no station).
  void setStation(double offsetHz, double rangeHz, double wpm) { cwOffsetHz_ = offsetHz; cwRangeHz_ = rangeHz; cwWpm_ = wpm; queueDraw(); }
  // What the widget shows, on any cairo context (the widget's own, or an image).
  void render(cairo_t* cr, int w, int h);

 private:
  void setDetached(bool detached);
  void detach();
  void toggleOnDoubleClick(GtkWidget* w);
  void queueDraw();
  void detachedDestroyed();
  static void draw(GtkDrawingArea*, cairo_t* cr, int w, int h, gpointer self);
  void fade(int64_t nowUs);
  void renderTube(cairo_t* cr, double x0, double y0, double side);
  GtkWidget* stack_;
  GtkWidget* area_;
  GSimpleAction* detachAction_;
  GtkWidget* detachedWindow_ = nullptr;
  GtkWidget* detachedArea_ = nullptr;
  std::deque<ScopePoint> pts_;
  std::vector<float> glow_;      // XY: the light left on the screen, kGlow x kGlow
  int64_t glowAt_ = 0;           // when glow_ was last faded (monotonic, us)
  std::vector<float> tones_;
  int toneMargin_ = 0;
  float mark_ = 0, space_ = 0;
  double cwOffsetHz_ = 0, cwRangeHz_ = 50, cwWpm_ = 0;
  Mode mode_ = Mode::Xy;
  Style style_ = Style::Tube;
  static constexpr size_t kMaxPoints = 600;   // lines
  static constexpr int kGlow = 256;           // the screen's own resolution; drawn scaled
  static constexpr double kGlowUnit = 0.40;   // a full-size tone reaches this share of the side from the middle
  static constexpr float kGlowGain = 0.16f;   // how fast the screen brightens where samples fall
  static constexpr double kPersistSec = 0.16; // the glow falls to 1/e in this time: about one character
  static constexpr size_t kMaxKeying = 2400;  // keying: twelve seconds of points, a strip at 5 WPM
  static constexpr double kKeyingPointSec = 0.005;   // CwKeyScope's
  static constexpr double kKeyingDits = 56;   // the strip is this many dits wide: a word and its gap
  static constexpr size_t kMaxVectors = 48;   // phase scope: about a second and a half of symbols
  static constexpr int kSize = 120;   // the eye's square, in px
};

}  // namespace gtty
