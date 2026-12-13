// The waveform view the slice editor and the sample editor share: a heading, an overview strip of
// the whole sample with the zoomed part boxed, the zoomed waveform, and a ruler in seconds. Zoom
// goes from the whole sample (a little room either side) down to 4 pixels a frame.
#include <algorithm>
#include <cmath>

#include "app/InstrumentView.h"
#include "app/Paper.h"
#include "app/WaveEdit.h"
#include "engine/Sample.h"

namespace twill {

using namespace wave_edit;

int InstrumentView::frame_at_x(int x) const { return int(std::floor(view_frame_ + (x - edit_wave_.x) * view_fpp_)); }

int InstrumentView::x_of_frame(double frame) const {
  return edit_wave_.x + int(std::floor((frame - view_frame_) / view_fpp_));
}

void InstrumentView::zoom_edit(float factor, int anchor_x) {
  if (!edit_sample_) return;
  const int w = std::max(1, edit_wave_.w > 0 ? edit_wave_.w : app_.content_rect().w);
  // The frame that stays put: under the pointer, or the editor's focus (the view's middle if it's
  // out of sight).
  double anchor_frame, anchor_off;
  if (anchor_x >= 0) {
    anchor_frame = view_frame_ + (anchor_x - edit_wave_.x) * view_fpp_;
    anchor_off = anchor_x - edit_wave_.x;
  } else {
    anchor_frame = edit_focus_frame();
    anchor_off = (anchor_frame - view_frame_) / view_fpp_;
    if (anchor_off < 0 || anchor_off > w) anchor_off = w * 0.5;
  }
  view_fpp_ = std::max(0.25, view_fpp_ * factor);
  clamp_edit_view();
  view_frame_ = anchor_frame - anchor_off * view_fpp_;
  clamp_edit_view();
  app_.invalidate(app_.content_rect());
}

void InstrumentView::clamp_edit_view() {
  if (!edit_sample_) return;
  const int w = std::max(1, edit_wave_.w > 0 ? edit_wave_.w : app_.content_rect().w);
  const double frames = edit_sample_->frames;
  view_fpp_ = std::max(0.25, std::min(std::max(0.25, frames * 1.04 / w), view_fpp_));
  const double span = w * view_fpp_;
  const double first = span >= frames ? (frames - span) / 2 : 0, last = span >= frames ? first : frames - span;
  view_frame_ = std::max(first, std::min(last, view_frame_));
}

void InstrumentView::show_frames(double a, double b) {
  const int w = std::max(1, edit_wave_.w);
  const double span = w * view_fpp_;
  // `a` in view, with a little room before it; up to `b` too if it fits.
  const double margin = span * 0.08;
  if (a < view_frame_ + margin || a > view_frame_ + span - margin) view_frame_ = a - margin;
  else if (b > view_frame_ + span && b - a < span - 2 * margin) view_frame_ = b + margin - span;
  clamp_edit_view();
  app_.invalidate(app_.content_rect());
}

void InstrumentView::edit_view_reset() {
  // Zoomed all the way out, once drawing knows the waveform's width.
  view_fpp_ = 1e12;
  view_frame_ = 0;
  edit_fit_ = true;
  overview_peaks_.clear();
  clamp_edit_view();
}

// --- Drawing ------------------------------------------------------------------------------------

void InstrumentView::draw_edit_heading(Canvas& c, const Rect& r, const char* title, const std::string& info) {
  const Theme& th = app_.theme();
  const Font& f = Font::get(FontFace::CondensedSemiBold, app_.u(kText));
  const Font& fb = Font::get(FontFace::CondensedBold, app_.u(kText + 2));
  const int pad = int(app_.u(12)), head_h = int(app_.u(30));
  const int base = fb.baseline_in(r.y, head_h);
  const float after = c.text(fb, r.x + pad, base, title, th.text, app_.u(kCapsSpacing));
  const float info_w = f.measure(info.c_str());
  c.text(f, r.right() - pad - info_w, base, info.c_str(), th.text, 0);
  const std::string name =
      fit_text(f, edit_sample_ ? edit_sample_->name : std::string(), r.right() - pad - info_w - app_.u(16) - (after + app_.u(12)));
  c.text(f, after + app_.u(12), base, name.c_str(), th.text_secondary, 0);
}

void InstrumentView::layout_edit(const Rect& r, int below) {
  const int pad = int(app_.u(12)), head_h = int(app_.u(30)), ov_h = int(app_.u(34));
  const int gap = int(app_.u(8)), tab_h = int(app_.u(18)), ruler_h = int(app_.u(22));
  edit_overview_ = Rect{r.x + pad, r.y + head_h, r.w - 2 * pad, ov_h};
  const int wave_top = edit_overview_.bottom() + gap + tab_h;
  edit_wave_ = Rect{r.x + pad, wave_top, r.w - 2 * pad, std::max(int(app_.u(40)), r.bottom() - pad - ruler_h - below - wave_top)};
  if (edit_fit_) view_fpp_ = 1e12, edit_fit_ = false;
  clamp_edit_view();  // to this width
}

void InstrumentView::draw_edit_overview(Canvas& c, int in_a, int in_b, const std::vector<int>& marks) {
  if (!edit_sample_) return;
  const Theme& th = app_.theme();
  const SampleData& s = *edit_sample_;
  const Rect& ov = edit_overview_;
  c.fill(ov, th.panel);
  if (int(overview_peaks_.size()) != ov.w) {
    overview_peaks_.assign(size_t(std::max(0, ov.w)), 0.0f);
    for (int x = 0; x < ov.w; ++x) {
      const int a = int(int64_t(x) * s.frames / ov.w), b = std::max(a + 1, int(int64_t(x + 1) * s.frames / ov.w));
      float pk = 0;
      for (int i = a; i < b && i < s.frames; i += std::max(1, (b - a) / 64)) pk = std::max(pk, std::fabs(level(s, i)));
      overview_peaks_[size_t(x)] = std::min(1.0f, pk);
    }
  }
  const int mid = ov.y + ov.h / 2;
  for (int x = 0; x < ov.w; ++x) {
    const int h = int(overview_peaks_[size_t(x)] * (ov.h / 2 - 2));
    const int fr = int(int64_t(x) * s.frames / ov.w);
    c.vline(ov.x + x, mid - h, mid + h + 1, fr >= in_a && fr < in_b ? th.text_secondary : th.grid_bar);
  }
  for (int m : marks) c.vline(ov.x + int(int64_t(m) * ov.w / std::max(1, s.frames)), ov.y, ov.bottom(), th.divider);
  const int a = ov.x + int(view_frame_ / s.frames * ov.w);
  const int b = ov.x + int((view_frame_ + edit_wave_.w * view_fpp_) / s.frames * ov.w);
  const int ca = std::max(ov.x, a), cb = std::min(ov.right(), std::max(a + 2, b));
  c.stroke_rect(Rect{ca, ov.y, std::max(2, cb - ca), ov.h}, std::max(2, int(app_.u(1.5f))), th.text);
}

void InstrumentView::draw_edit_wave(Canvas& c, int in_a, int in_b, Color col) {
  if (!edit_sample_) return;
  const Theme& th = app_.theme();
  const SampleData& s = *edit_sample_;
  const Rect& wave = edit_wave_;
  const int mid = wave.y + wave.h / 2, amp = wave.h / 2 - 2;
  if (view_fpp_ >= 1) {
    for (int x = 0; x < wave.w; ++x) {
      const double f0 = view_frame_ + x * view_fpp_;
      const int a = int(std::floor(f0)), b = std::max(a + 1, int(std::floor(f0 + view_fpp_)));
      if (b <= 0 || a >= s.frames) continue;
      float lo = 1, hi = -1;
      const int stride = std::max(1, (b - a) / 256);
      for (int i = std::max(0, a); i < std::min(s.frames, b); i += stride) {
        const float v = level(s, i);
        lo = std::min(lo, v), hi = std::max(hi, v);
      }
      const int y0 = mid - int(std::min(1.0f, hi) * amp), y1 = mid - int(std::max(-1.0f, lo) * amp);
      c.vline(wave.x + x, y0, std::max(y0 + 1, y1 + 1), a >= in_a && a < in_b ? col : th.grid_bar);
    }
  } else {
    // Zoomed past a frame per pixel: the samples joined up, each frame a dot.
    int last_y = -1;
    for (int x = 0; x < wave.w; ++x) {
      const double fr = view_frame_ + x * view_fpp_;
      const int i = int(std::floor(fr));
      if (i < 0 || i + 1 >= s.frames) continue;
      const double u = fr - i;
      const float v = float(level(s, i) * (1 - u) + level(s, i + 1) * u);
      const int y = mid - int(std::max(-1.0f, std::min(1.0f, v)) * amp);
      if (last_y < 0) last_y = y;
      c.vline(wave.x + x, std::min(last_y, y), std::max(last_y, y) + 1, i >= in_a && i < in_b ? col : th.grid_bar);
      last_y = y;
    }
    if (view_fpp_ <= 1.0 / 6)
      for (int i = std::max(0, int(view_frame_)); i < s.frames && x_of_frame(i) < wave.right(); ++i) {
        const int x = x_of_frame(i);
        if (x < wave.x) continue;
        const int y = mid - int(std::max(-1.0f, std::min(1.0f, level(s, i))) * amp);
        c.fill(Rect{x - 2, y - 2, 5, 5}, th.text);
      }
  }
  c.hline(wave.x, wave.right(), mid, th.divider);
}

void InstrumentView::draw_edit_ruler(Canvas& c) {
  const Theme& th = app_.theme();
  const Font& fs = Font::get(FontFace::CondensedSemiBold, app_.u(kSmall));
  const Rect& wave = edit_wave_;
  const Rect ruler{wave.x, wave.bottom(), wave.w, int(app_.u(22))};
  const double span_s = wave.w * view_fpp_ / kRate;
  const double min_step = span_s * app_.u(80) / std::max(1, wave.w);
  static const double kSteps[] = {0.0001, 0.0002, 0.0005, 0.001, 0.002, 0.005, 0.01, 0.02, 0.05,
                                  0.1,    0.2,    0.5,    1,     2,     5,     10,   20,   60};
  double step = kSteps[17];
  for (double st : kSteps)
    if (st >= min_step) {
      step = st;
      break;
    }
  // From 0 (the view can start a little before the sample), counted in steps so as not to drift.
  const long first = std::max(0L, long(std::ceil(view_frame_ / kRate / step)));
  for (long k = first; k * step < view_frame_ / kRate + span_s; ++k) {
    const double sec = k * step;
    const int x = x_of_frame(sec * kRate);
    if (x < wave.x || x >= wave.right()) continue;
    c.vline(x, ruler.y, ruler.y + int(app_.u(5)), th.text_secondary);
    const std::string lab = seconds_text(sec, step);
    if (x + app_.u(3) + fs.measure(lab.c_str()) > ruler.right()) continue;  // no room for it
    c.text(fs, x + app_.u(3), fs.baseline_in(ruler.y + int(app_.u(3)), ruler.h - int(app_.u(3))), lab.c_str(),
           th.text_secondary, 0);
  }
}

// --- The pointer ---------------------------------------------------------------------------------

bool InstrumentView::pointer_edit_view(const Gesture& g) {
  if (!edit_sample_) return false;
  const bool on_wave = edit_wave_.contains(g.start_x, g.start_y);
  const bool on_overview = edit_overview_.contains(g.start_x, g.start_y);
  switch (g.kind) {
    case Gesture::Wheel:
      if (on_wave || on_overview) {
        if (g.wheel_y != 0) zoom_edit(g.wheel_y > 0 ? 0.8f : 1.25f, on_wave ? g.x : -1);
        else if (g.wheel_x != 0) {
          view_frame_ += g.wheel_x * 40 * view_fpp_;
          clamp_edit_view();
          app_.invalidate(app_.content_rect());
        }
      }
      return true;
    case Gesture::Pinch:
      if (on_wave && g.scale > 0) zoom_edit(1 / g.scale, g.x);
      return true;
    case Gesture::Tap:
      if (!on_overview) return false;
      view_frame_ = double(g.x - edit_overview_.x) / std::max(1, edit_overview_.w) * edit_sample_->frames -
                    edit_wave_.w * view_fpp_ * 0.5;
      clamp_edit_view();
      app_.invalidate(app_.content_rect());
      return true;
    default:
      return false;
  }
}

void InstrumentView::pan_edit(int dx) {
  view_frame_ -= dx * view_fpp_;
  clamp_edit_view();
  app_.invalidate(app_.content_rect());
}

}  // namespace twill
