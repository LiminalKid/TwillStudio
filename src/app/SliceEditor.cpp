// The slice editor: a Slicer's sample across the whole screen, to place its slices by hand.
// Opened from the Sound page's Edit slices row. Left/Right choose a slice, A held + Left/Right
// moves its start, A splits it, Up/Down zoom, Y plays it, X opens its panel and B goes back.
// Any change makes the slicing By hand, starting from the slices as they were.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/InstrumentView.h"
#include "app/Paper.h"
#include "app/WaveEdit.h"
#include "engine/Engine.h"
#include "engine/Sample.h"
#include "engine/Snapshot.h"

namespace twill {

using namespace wave_edit;

namespace {

constexpr int kMinGap = kRate / 500;   // 2 ms: the least a slice can be

std::string percent_or_off(float v) {
  if (v <= 0) return "Off";
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v * 100);
  return b;
}

}  // namespace

void InstrumentView::change_track(const std::function<void(Track&)>& f) {
  const int track = app_.track();
  Track copy = app_.project().tracks[size_t(track)];
  f(copy);
  app_.history().change_track(track, copy);
}

std::vector<float> InstrumentView::cuts_by_hand() const {
  const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
  if (!sm.slice_cuts.empty()) return sm.slice_cuts;
  std::vector<float> cuts;
  if (std::shared_ptr<const SampleData> s = app_.load_sample(sm.sample)) {
    const std::vector<int> pts = slice_points_for(*s, sm);
    for (size_t i = 1; i + 1 < pts.size(); ++i) cuts.push_back(frac_of(pts[i], s->frames));
  } else {
    for (int i = 1; i < sm.slices; ++i) cuts.push_back(sm.start + (sm.end - sm.start) * i / sm.slices);
  }
  if (cuts.empty()) cuts.push_back((sm.start + sm.end) / 2);  // two slices, at least
  return cuts;
}

void InstrumentView::step_slice_mode(int step) {
  const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
  const int now = int(sm.get(kParamSliceMode) + 0.5f), next = std::max(0, std::min(2, now + step));
  if (next == now) return;
  if (next < 2) {
    change_track([next](Track& tr) { tr.sampler.set(kParamSliceMode, float(next)); });
    return;
  }
  const std::vector<float> cuts = cuts_by_hand();
  slice_sel_ = 0;
  change_track([cuts](Track& tr) { tr.sampler.slice_cuts = cuts; });
}

std::vector<int> InstrumentView::slice_frames() const {
  const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
  if (!edit_sample_) return {};
  return slice_points_for(*edit_sample_, sm);
}

// --- Opening and closing ---------------------------------------------------------------------------

void InstrumentView::open_slices() {
  const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
  edit_sample_ = app_.load_sample(sm.sample);
  if (!edit_sample_) {
    app_.message(sm.sample.empty() ? "Pick a sample first" : "Can't read the sample");
    return;
  }
  slices_open_ = true;
  slice_sounding_.clear();
  slice_tabs_rect_ = Rect{};
  saved_slices_sel_ = sel_;
  slice_moving_ = slice_a_down_ = false;
  drag_slice_ = -1;
  overview_peaks_.clear();
  const std::vector<int> pts = slice_frames();
  slice_sel_ = std::max(0, std::min(int(pts.size()) - 2, slice_sel_));
  edit_view_reset();
  app_.invalidate(app_.content_rect());
}

void InstrumentView::close_slices() {
  if (!slices_open_) return;
  if (slice_moving_) app_.history().end_group();
  slices_open_ = slice_moving_ = false;
  drag_slice_ = -1;
  edit_sample_.reset();
  overview_peaks_.clear();
  sel_ = saved_slices_sel_;
  app_.invalidate(app_.content_rect());
}

void InstrumentView::slices_tick() {
  // The track it edits is gone, isn't a Slicer now or has another sample: put away.
  const Track& t = app_.project().tracks[size_t(app_.track())];
  if (t.instrument != InstrumentType::Sampler || t.sampler.mode != SamplerMode::Slice ||
      !edit_sample_ || app_.load_sample(t.sampler.sample) != edit_sample_) {
    close_slices();
    return;
  }
  // The slices sounding (the song playing them, or Y): lit in the tab row, redrawn when they change.
  std::vector<int> now;
  app_.engine().sounding_zones(app_.track(), now);
  std::sort(now.begin(), now.end());
  now.erase(std::unique(now.begin(), now.end()), now.end());
  if (now != slice_sounding_) {
    slice_sounding_ = std::move(now);
    app_.invalidate(slice_tabs_rect_.empty() ? app_.content_rect() : slice_tabs_rect_);
  }
  if (slice_play_us_ && app_.platform().micros() < slice_play_us_ + uint64_t(slice_play_to_ - slice_play_from_) * 1000000 / kRate + 50000)
    app_.invalidate(edit_wave_);
  else if (slice_play_us_) {
    slice_play_us_ = 0;
    app_.invalidate(edit_wave_);
  }
}

// --- Changes ------------------------------------------------------------------------------------

void InstrumentView::set_slice_start(int i, int frame, int dir, bool exact) {
  const std::vector<int> pts = slice_frames();
  const int n = int(pts.size()) - 1;
  if (i < 0 || i >= n || !edit_sample_) return;
  const SampleData& s = *edit_sample_;
  const int lo = i == 0 ? 0 : pts[size_t(i - 1)] + kMinGap, hi = pts[size_t(i + 1)] - kMinGap;
  if (lo > hi) return;
  const int at = std::max(lo, std::min(hi, frame));
  const int to = exact ? at : snap_to_zero(s, at, pts[size_t(i)], dir, lo, hi);
  if (to == pts[size_t(i)]) return;
  std::vector<float> cuts = cuts_by_hand();
  const int frames = s.frames;
  change_track([i, to, frames, cuts](Track& tr) {
    tr.sampler.slice_cuts = cuts;
    if (i == 0) tr.sampler.start = frac_of(to, frames);
    else tr.sampler.slice_cuts[size_t(i - 1)] = frac_of(to, frames);
  });
}

void InstrumentView::split_slice(int i, int at_frame) {
  const std::vector<int> pts = slice_frames();
  const int n = int(pts.size()) - 1;
  if (i < 0 || i >= n || !edit_sample_) return;
  if (n >= kMaxSlices) {
    app_.message("64 slices at most");
    return;
  }
  const SampleData& s = *edit_sample_;
  const int a = pts[size_t(i)], b = pts[size_t(i + 1)];
  if (b - a < 2 * kMinGap + 2) {
    app_.message("Too short to split");
    return;
  }
  int at = at_frame;
  if (at < 0) {
    // The strongest hit inside it, away from its ends; else its middle.
    const int edge = kRate / 50;
    float best = -1;
    at = (a + b) / 2;
    for (const Onset& o : s.onsets)
      if (o.frame > a + edge && o.frame < b - edge && o.strength > best) best = o.strength, at = o.frame;
  }
  const int lo = a + kMinGap, hi = b - kMinGap;
  at = snap_to_zero(s, std::max(lo, std::min(hi, at)), at, 0, lo, hi);
  std::vector<float> cuts = cuts_by_hand();
  const float c = frac_of(at, s.frames);
  cuts.insert(std::upper_bound(cuts.begin(), cuts.end(), c), c);
  change_track([cuts, i](Track& tr) {
    tr.sampler.slice_cuts = cuts;
    // Both halves keep the slice's sends; the slices after it move up one.
    std::vector<SamplerSettings::SliceSends>& s = tr.sampler.slice_sends;
    if (size_t(i) < s.size()) s.insert(s.begin() + i + 1, s[size_t(i)]);
    if (s.size() > size_t(kMaxSlices)) s.resize(size_t(kMaxSlices));
  });
  slice_sel_ = i + 1;
  show_slice(slice_sel_);
}

void InstrumentView::join_slice(int i) {
  const std::vector<int> pts = slice_frames();
  if (i < 1 || i >= int(pts.size()) - 1) return;
  std::vector<float> cuts = cuts_by_hand();
  if (size_t(i - 1) >= cuts.size()) return;
  cuts.erase(cuts.begin() + (i - 1));
  // The last cut going leaves one slice: the slicing goes back to Equal, at the Slices setting.
  // The joined slice keeps the earlier one's sends; the slices after it move down one.
  change_track([cuts, i](Track& tr) {
    tr.sampler.slice_cuts = cuts;
    std::vector<SamplerSettings::SliceSends>& s = tr.sampler.slice_sends;
    if (size_t(i) < s.size()) s.erase(s.begin() + i);
  });
  slice_sel_ = i - 1;
}

void InstrumentView::play_slice(int i) {
  const std::vector<int> pts = slice_frames();
  if (i < 0 || i >= int(pts.size()) - 1 || app_.engine().playing()) return;
  const Track& t = app_.project().tracks[size_t(app_.track())];
  slice_play_from_ = pts[size_t(i)];
  slice_play_to_ = pts[size_t(i + 1)];
  slice_play_us_ = app_.platform().micros();
  ++slice_plays_;
  const float secs = float(slice_play_to_ - slice_play_from_) / kRate;
  app_.engine().audition(app_.track(), uint8_t(std::max(0, std::min(127, t.sampler.root + i))), secs + 0.05f);
}

// --- The view -----------------------------------------------------------------------------------

void InstrumentView::show_slice(int i) {
  const std::vector<int> pts = slice_frames();
  if (i >= 0 && i < int(pts.size()) - 1) show_frames(pts[size_t(i)], pts[size_t(i + 1)]);
}

// --- Input --------------------------------------------------------------------------------------

void InstrumentView::slices_input() {
  const InputTracker& in = app_.input();
  const std::vector<int> pts = slice_frames();
  const int n = int(pts.size()) - 1;
  if (n < 1) return close_slices();
  slice_sel_ = std::max(0, std::min(n - 1, slice_sel_));
  if (in.pressed(kB) && !in.held(kA)) return close_slices();
  if (in.pressed(kX)) return slices_panel();
  if (in.pressed(kY)) play_slice(slice_sel_);
  if (in.pressed(kA)) slice_a_down_ = true;
  const int step = in.pressed_or_repeat(kRight) ? 1 : in.pressed_or_repeat(kLeft) ? -1 : 0;
  if (in.held(kA)) {
    // A held + Left/Right: the slice's start, a pixel at a time (finer zoomed in), ten with R
    // held too, as R means bigger steps elsewhere. With L, exactly a sample (ten with R), not
    // snapped. One undo step.
    if (step) {
      if (!slice_moving_) app_.history().begin_group(), slice_moving_ = true;
      const bool exact = in.held(kL);
      const int by = (exact ? 1 : std::max(1, int(std::lround(view_fpp_)))) * (in.held(kR) ? 10 : 1);
      set_slice_start(slice_sel_, pts[size_t(slice_sel_)] + step * by, step, exact);
      show_slice(slice_sel_);
      app_.invalidate(app_.content_rect());
    }
  } else if (step && (in.held(kL) || in.held(kR))) {
    zoom_edit(step > 0 ? 0.5f : 2.0f, -1);
  } else if (step) {
    slice_sel_ = std::max(0, std::min(n - 1, slice_sel_ + step));
    show_slice(slice_sel_);
    app_.invalidate(app_.content_rect());
  }
  if (in.pressed_or_repeat(kUp)) zoom_edit(0.5f, -1);
  if (in.pressed_or_repeat(kDown)) zoom_edit(2.0f, -1);
  if (in.released(kA) && slice_a_down_) {
    slice_a_down_ = false;
    if (slice_moving_) {
      app_.history().end_group();
      slice_moving_ = false;
      play_slice(slice_sel_);
    } else {
      split_slice(slice_sel_, -1);
    }
    app_.invalidate(app_.content_rect());
  }
}

void InstrumentView::slices_panel() {
  const int i = slice_sel_;
  std::vector<InspectorField> fields;
  fields.push_back({"Join to the one before",
                    [this] { return slice_sel_ == 0 ? std::string("(slice 1)") : std::string("press A"); }, nullptr,
                    [this] {
                      if (slice_sel_ == 0) return;
                      join_slice(slice_sel_);
                      app_.close_inspector();
                      app_.invalidate(app_.content_rect());
                    }});
  fields.back().help = "Makes this slice and the one before it a single slice.";
  fields.push_back({"Slicing mode",
                    [this] {
                      const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
                      return format_param(kParamSliceMode, sm.get(kParamSliceMode));
                    },
                    [this](int step, bool) {
                      step_slice_mode(step);
                      const int n = int(slice_frames().size()) - 1;
                      slice_sel_ = std::max(0, std::min(n - 1, slice_sel_));
                      app_.invalidate(app_.content_rect());
                    }});
  fields.back().help = "Equal cuts the region into equal slices, At transients where sounds begin, By hand where you put them.";
  fields.push_back({"Slices",
                    [this] {
                      const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
                      if (!sm.slice_cuts.empty()) return std::to_string(sm.slice_cuts.size() + 1) + " (by hand)";
                      return std::to_string(sm.slices) + (sm.slice_transients ? " at most" : "");
                    },
                    [this](int step, bool coarse) {
                      const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
                      if (!sm.slice_cuts.empty()) return;
                      const int v = std::max(2, std::min(kMaxSlices, sm.slices + step * (coarse ? 4 : 1)));
                      change_track([v](Track& tr) { tr.sampler.slices = v; });
                      app_.invalidate(app_.content_rect());
                    }});
  fields.back().help = "How many slices. By hand, the cuts you make decide it.";
  using Sends = SamplerSettings::SliceSends;
  struct Send {
    const char* label;
    float Sends::*member;
  };
  for (Send s : {Send{"Reverb", &Sends::reverb}, Send{"Delay", &Sends::delay}, Send{"Chorus", &Sends::chorus}}) {
    InspectorField f{s.label,
                     [this, s] {
                       const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
                       return percent_or_off(sm.slice_send(slice_sel_).*(s.member));
                     },
                     [this, s](int step, bool coarse) {
                       const int k = slice_sel_;
                       change_track([&](Track& tr) {
                         float& v = tr.sampler.slice_send_ref(k).*(s.member);
                         v = std::max(0.0f, std::min(1.0f, v + step * (coarse ? 0.1f : 0.02f)));
                       });
                     }};
    f.help = "Sends this slice to the effect, on top of the track's own send.";
    fields.push_back(f);
  }
  app_.open_inspector("Slice " + std::to_string(i + 1), std::move(fields));
  app_.set_inspector_y([this] { play_slice(slice_sel_); });  // Y plays it here too, to hear a send
}

std::vector<Hint> InstrumentView::slices_hints() const {
  // Most needed first: the bar shows as many as fit.
  return {{"Left/Right", "slice"}, {"Y", "listen"}, {"X", "slice settings"}, {"A+Left/Right", "move (+L exact)"},
          {"A", "split"},          {"B", "back"},   {"Up/Down", "zoom"}};
}

// --- The pointer ---------------------------------------------------------------------------------

void InstrumentView::pointer_slices(const Gesture& g) {
  const std::vector<int> pts = slice_frames();
  const int n = int(pts.size()) - 1;
  if (n < 1 || !edit_sample_) return;
  if (pointer_edit_view(g)) return;
  const bool on_wave = edit_wave_.contains(g.start_x, g.start_y);
  // The slice whose start marker is near x (-1: none).
  auto marker_near = [&](int x) {
    const int reach = std::max(4, int(app_.u(8)));
    int best = -1, best_d = reach + 1;
    for (int i = 0; i < n; ++i) {
      const int d = std::abs(x_of_frame(pts[size_t(i)]) - x);
      if (d < best_d) best = i, best_d = d;
    }
    return best;
  };
  auto slice_at = [&](int x) {
    const int f = frame_at_x(x);
    int i = 0;
    while (i + 1 < n && f >= pts[size_t(i + 1)]) ++i;
    return i;
  };
  switch (g.kind) {
    case Gesture::Tap:
      if (!on_wave) return;
      if (g.button == 2)      if (!on_wave) return;
      if (g.button == 2) {  // right-click on a marker: that cut goes
        const int m = marker_near(g.x);
        if (m >= 1) join_slice(m);
      } else if (g.taps == 2) {
        split_slice(slice_at(g.x), frame_at_x(g.x));
      } else {
        slice_sel_ = slice_at(g.x);
        play_slice(slice_sel_);
      }
      app_.invalidate(app_.content_rect());
      return;
    case Gesture::DragStart:
      if (!on_wave) return;
      drag_slice_ = marker_near(g.start_x);
      if (drag_slice_ >= 0) {
        slice_sel_ = drag_slice_;
        app_.history().begin_group();
      } else {
        drag_slice_ = -2;  // panning
      }
      return;
    case Gesture::Drag:
      if (drag_slice_ >= 0) {
        set_slice_start(drag_slice_, frame_at_x(g.x), g.dx > 0 ? 1 : g.dx < 0 ? -1 : 0);
        app_.invalidate(app_.content_rect());
      } else if (drag_slice_ == -2) {
        pan_edit(g.dx);
      }
      return;
    case Gesture::DragEnd:
    case Gesture::Cancel:
      if (drag_slice_ >= 0) {
        app_.history().end_group();
        if (g.kind == Gesture::DragEnd) play_slice(drag_slice_);
      }
      drag_slice_ = -1;
      app_.invalidate(app_.content_rect());
      return;
    default:
      return;
  }
}

// --- Drawing ------------------------------------------------------------------------------------

void InstrumentView::draw_slices(Canvas& c, const Rect& r) {
  const Theme& th = app_.theme();
  c.fill(r, th.background);
  if (!edit_sample_) return;
  const Color col = app_.track_colour(app_.track());
  const std::vector<int> pts = slice_frames();
  const int n = int(pts.size()) - 1;
  if (n < 1) return;
  slice_sel_ = std::max(0, std::min(n - 1, slice_sel_));
  const Font& fs = Font::get(FontFace::CondensedSemiBold, app_.u(kSmall));
  const int rule = std::max(1, int(app_.u(1)));

  // Heading: the sample on the left, the chosen slice on the right.
  const double secs = double(pts[size_t(slice_sel_ + 1)] - pts[size_t(slice_sel_)]) / kRate;
  char info[96];
  std::snprintf(info, sizeof info, "Slice %d of %d,  starts at %.3f s,  %s long", slice_sel_ + 1, n,
                double(pts[size_t(slice_sel_)]) / kRate, length_text(secs).c_str());
  draw_edit_heading(c, r, "EDIT SLICES", info);

  // The overview (the slices marked), then the zoomed waveform with the chosen slice shaded.
  layout_edit(r, 0);
  draw_edit_overview(c, pts.front(), pts.back(), std::vector<int>(pts.begin() + 1, pts.end() - 1));
  const Rect& wave = edit_wave_;
  const int tab_h = int(app_.u(18));
  c.fill(wave, th.panel);
  const int sel_a = x_of_frame(pts[size_t(slice_sel_)]), sel_b = x_of_frame(pts[size_t(slice_sel_ + 1)]);
  {
    const int a = std::max(wave.x, sel_a), b = std::min(wave.right(), sel_b);
    if (b > a) c.fill(Rect{a, wave.y, b - a, wave.h}, col.with_alpha(40));
  }
  draw_edit_wave(c, pts.front(), pts.back(), col);
  // The slices sounding: a band across each one's whole width in the tab row, so even a slice too
  // narrow for its number shows when it plays.
  slice_tabs_rect_ = Rect{wave.x, wave.y - tab_h, wave.w, tab_h};
  for (int s : slice_sounding_) {
    if (s < 0 || s >= n) continue;
    const int a = std::max(wave.x, x_of_frame(pts[size_t(s)])), b = std::min(wave.right(), x_of_frame(pts[size_t(s + 1)]));
    if (b > a) c.fill(Rect{a, wave.y - tab_h, b - a, tab_h}, th.text);  // not the chosen tab's colour
  }
  // Markers and their tabs: the chosen slice's in the track's colour, wider.
  const int mw = std::max(2, int(app_.u(1.5f)));
  for (int i = 0; i <= n; ++i) {
    const int x = x_of_frame(pts[size_t(i)]);
    if (x < wave.x - 1 || x > wave.right()) continue;
    const bool chosen = i == slice_sel_;
    const bool end = i == n;
    c.fill(Rect{x - (chosen ? mw / 2 : 0), wave.y - (end ? 0 : tab_h), chosen ? 2 * mw : mw, wave.h + (end ? 0 : tab_h)},
           end ? th.text : chosen ? col : th.text_secondary);
    if (end) continue;
    const std::string num = std::to_string(i + 1);
    const int tw = int(fs.measure(num.c_str())) + int(app_.u(8));
    const int next_x = x_of_frame(pts[size_t(i + 1)]);
    if (next_x - x < tw + 2 && !chosen) continue;  // no room: the number left off
    const Rect tab{x, wave.y - tab_h, tw, tab_h};
    const bool lit = std::find(slice_sounding_.begin(), slice_sounding_.end(), i) != slice_sounding_.end();
    c.fill(tab, chosen ? col : lit ? th.text : th.text_secondary);
    c.text(fs, tab.x + app_.u(4), fs.baseline_in(tab.y, tab.h), num.c_str(), th.background, 0);
  }
  // Where a slice being played has got to.
  if (slice_play_us_) {
    const double played = double(app_.platform().micros() - slice_play_us_) / 1e6 * kRate;
    const double fr = slice_play_from_ + played;
    if (fr < slice_play_to_) {
      const int x = x_of_frame(fr);
      if (x >= wave.x && x < wave.right()) c.fill(Rect{x, wave.y, std::max(1, rule), wave.h}, th.text);
    }
  }
  c.stroke_rect(wave, 1, th.divider);
  draw_edit_ruler(c);
}

}  // namespace twill
