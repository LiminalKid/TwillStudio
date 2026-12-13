// The sample editor: a Sampler's sample across the whole screen, to set Start, End and the loop.
// Opened from the Sound page's Edit sample row. Left/Right choose a point, A held + Left/Right
// moves it (R too: ten times as far), Up/Down zoom, Y plays (a loop keeps playing until Y again),
// X opens the panel (the loop, Find a loop, Crossfade, and edited copies: Normalize, Crop, fades),
// B goes back. With a loop point chosen, the loop tuner under the waveform shows the end of the
// loop running into its start.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/InstrumentView.h"
#include "app/Paper.h"
#include "app/WaveEdit.h"
#include "engine/Engine.h"
#include "engine/LoopFinder.h"
#include "engine/Sample.h"
#include "engine/Snapshot.h"

namespace twill {

using namespace wave_edit;

namespace {

constexpr int kMinGap = kRate / 500;  // 2 ms: the shortest the sample or its loop can be
constexpr int kFadeSteps[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000};

const char* mark_name(int m) {
  switch (m) {
    case InstrumentView::kMarkStart: return "Start";
    case InstrumentView::kMarkLoopStart: return "Loop start";
    case InstrumentView::kMarkLoopEnd: return "Loop end";
    default: return "End";
  }
}

// A frame as the fraction stored, with the sample's last frame's end as 1.
float stored(int frame, int frames) { return frame >= frames ? 1.0f : frac_of(frame, frames); }

// "Pad.wav" (or "Pad edit 2.wav") -> "Pad".
std::string base_name(const std::string& path) {
  std::string n = path.substr(path.find_last_of('/') + 1);
  n = n.substr(0, n.find_last_of('.'));
  const size_t e = n.rfind(" edit ");
  if (e != std::string::npos && e + 6 < n.size() && n.find_first_not_of("0123456789", e + 6) == std::string::npos) n.resize(e);
  return n.empty() ? std::string("Sample") : n;
}

int step_fade(int ms, int step) {
  const int n = int(sizeof kFadeSteps / sizeof kFadeSteps[0]);
  int i = 0;
  while (i + 1 < n && kFadeSteps[i] < ms) ++i;
  return kFadeSteps[std::max(0, std::min(n - 1, i + step))];
}

}  // namespace

double InstrumentView::edit_focus_frame() const {
  if (slices_open_) {
    const std::vector<int> pts = slice_frames();
    return slice_sel_ < int(pts.size()) ? pts[size_t(slice_sel_)] : view_frame_;
  }
  return mark_frame(mark_sel_);
}

// --- Points ---------------------------------------------------------------------------------------

std::vector<int> InstrumentView::marks_shown() const {
  const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
  if (sm.loop == LoopMode::Off) return {kMarkStart, kMarkEnd};
  return {kMarkStart, kMarkLoopStart, kMarkLoopEnd, kMarkEnd};
}

int InstrumentView::mark_frame(int mark) const {
  if (!edit_sample_) return 0;
  const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
  const int n = edit_sample_->frames;
  const int a = std::min(n - 1, frame_of(sm.start, n)), b = std::max(a + 1, frame_of(sm.end, n));
  switch (mark) {
    case kMarkStart: return a;
    case kMarkEnd: return b;
    case kMarkLoopStart: return std::max(a, std::min(b - 1, frame_of(sm.loop_start, n)));  // as the engine plays it
    default: {
      const int la = std::max(a, std::min(b - 1, frame_of(sm.loop_start, n)));
      return std::max(la + 1, std::min(b, frame_of(sm.loop_end, n)));
    }
  }
}

void InstrumentView::set_mark(int mark, int frame, int dir, bool exact) {
  if (!edit_sample_) return;
  const SampleData& s = *edit_sample_;
  const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
  const bool loop = sm.loop != LoopMode::Off;
  const int a = mark_frame(kMarkStart), b = mark_frame(kMarkEnd);
  const int la = mark_frame(kMarkLoopStart), lb = mark_frame(kMarkLoopEnd);
  int lo = 0, hi = s.frames;
  switch (mark) {
    case kMarkStart: hi = loop ? std::min(la, b - kMinGap) : b - kMinGap; break;
    case kMarkLoopStart: lo = a, hi = lb - kMinGap; break;
    case kMarkLoopEnd: lo = la + kMinGap, hi = b; break;
    default: lo = loop ? std::max(lb, a + kMinGap) : a + kMinGap; break;
  }
  if (lo > hi) return;
  const int old = mark_frame(mark);
  frame = std::max(lo, std::min(hi, frame));
  // The very end stays the very end; elsewhere a point snaps to a zero crossing (unless exact).
  const int to = frame >= s.frames ? s.frames
                 : exact           ? frame
                                   : snap_to_zero(s, frame, old, dir, lo, std::min(hi, s.frames - 1));
  if (to == old) return;
  const int frames = s.frames;
  change_track([mark, to, frames, la, lb](Track& tr) {
    SamplerSettings& m = tr.sampler;
    switch (mark) {
      case kMarkStart: m.start = stored(to, frames); break;
      case kMarkEnd: m.end = stored(to, frames); break;
      case kMarkLoopStart: m.loop_start = stored(to, frames), m.loop_end = stored(lb, frames); break;
      default: m.loop_end = stored(to, frames), m.loop_start = stored(la, frames); break;
    }
  });
}

// --- Opening and closing ----------------------------------------------------------------------------

void InstrumentView::open_sample_editor() {
  const SamplerSettings& sm = app_.project().tracks[size_t(app_.track())].sampler;
  edit_sample_ = app_.load_sample(sm.sample);
  if (!edit_sample_) {
    app_.message(sm.sample.empty() ? "Pick a sample first" : "Can't read the sample");
    return;
  }
  sample_open_ = true;
  saved_sample_sel_ = sel_;
  mark_sel_ = kMarkStart;
  mark_moving_ = mark_a_down_ = false;
  drag_mark_ = -1;
  edit_view_reset();
  app_.invalidate(app_.content_rect());
}

void InstrumentView::close_sample_editor() {
  if (!sample_open_) return;
  if (mark_moving_) app_.history().end_group();
  stop_preview();
  sample_open_ = mark_moving_ = false;
  drag_mark_ = -1;
  edit_sample_.reset();
  overview_peaks_.clear();
  sel_ = saved_sample_sel_;
  app_.invalidate(app_.content_rect());
}

void InstrumentView::sample_tick() {
  const Track& t = app_.project().tracks[size_t(app_.track())];
  if (t.instrument != InstrumentType::Sampler || t.sampler.mode != SamplerMode::Single) {
    close_sample_editor();
    return;
  }
  // Another sample in the track (an edited copy, or undo going back past one): shown instead.
  std::shared_ptr<const SampleData> now = app_.load_sample(t.sampler.sample);
  if (!now) {
    close_sample_editor();
    return;
  }
  if (now != edit_sample_) {
    const double was = edit_sample_ ? edit_sample_->frames : now->frames;
    edit_sample_ = now;
    overview_peaks_.clear();
    if (std::fabs(was - now->frames) > 0.5) edit_view_reset();  // another length: zoomed out again
    clamp_edit_view();
    app_.invalidate(app_.content_rect());
  }
  const std::vector<int> marks = marks_shown();
  if (std::find(marks.begin(), marks.end(), mark_sel_) == marks.end()) mark_sel_ = kMarkStart;
  if (preview_pitch_ >= 0) {
    // Without a loop, the preview is over once it has played to End.
    if (t.sampler.loop == LoopMode::Off && !t.sampler.reverse &&
        double(app_.platform().micros() - preview_us_) / 1e6 * kRate > mark_frame(kMarkEnd) - mark_frame(kMarkStart) + 0.1 * kRate)
      stop_preview();
    app_.invalidate(app_.content_rect());
  }
}

// --- Playing -------------------------------------------------------------------------------------

void InstrumentView::start_preview() {
  stop_preview();
  const Track& t = app_.project().tracks[size_t(app_.track())];
  preview_pitch_ = std::max(0, std::min(127, t.sampler.root));  // at the sample's own pitch
  preview_us_ = app_.platform().micros();
  app_.engine().live_note(app_.track(), uint8_t(preview_pitch_), 100);
  app_.invalidate(app_.content_rect());
}

void InstrumentView::stop_preview() {
  if (preview_pitch_ < 0) return;
  app_.engine().live_note(app_.track(), uint8_t(preview_pitch_), 0);
  preview_pitch_ = -1;
  preview_us_ = 0;
  app_.invalidate(app_.content_rect());
}

// --- Finding a loop ------------------------------------------------------------------------------

void InstrumentView::find_loop() {
  if (!edit_sample_) return;
  const int a = mark_frame(kMarkStart), b = mark_frame(kMarkEnd);
  if (loops_for_ != edit_sample_.get() || loops_from_ != a || loops_to_ != b) {
    std::vector<LoopCandidate> found = find_loops(*edit_sample_, a, b, 8);
    loops_found_.clear();
    for (const LoopCandidate& c : found) loops_found_.push_back({c.start, c.end});
    loops_for_ = edit_sample_.get(), loops_from_ = a, loops_to_ = b, loop_next_ = 0;
  }
  if (loops_found_.empty()) {
    app_.message("No good loop between Start and End");
    return;
  }
  const int n = int(loops_found_.size()), i = loop_next_ % n;
  const std::pair<int, int> l = loops_found_[size_t(i)];
  loop_next_ = i + 1;
  const int frames = edit_sample_->frames;
  change_track([l, frames](Track& tr) {
    if (tr.sampler.loop == LoopMode::Off) tr.sampler.loop = LoopMode::Forward;
    tr.sampler.loop_start = stored(l.first, frames);
    tr.sampler.loop_end = stored(l.second, frames);
  });
  mark_sel_ = kMarkLoopEnd;
  show_frames(l.second, l.second);
  app_.message("Loop " + std::to_string(i + 1) + " of " + std::to_string(n) + (n > 1 ? " (again for the next)" : ""));
  start_preview();
}

// --- Edited copies ------------------------------------------------------------------------------

void InstrumentView::edit_copy(const char* what,
                               const std::function<bool(std::vector<float>& data, int channels, SamplerSettings& sm)>& edit) {
  if (!edit_sample_) return;
  const SampleData& s = *edit_sample_;
  const int ch = s.channels;
  std::vector<float> data(size_t(s.frames) * size_t(ch));
  for (int i = 0; i < s.frames; ++i)
    for (int c = 0; c < ch; ++c) data[size_t(i * ch + c)] = s.at(i, c);
  SamplerSettings sm = app_.project().tracks[size_t(app_.track())].sampler;
  if (!edit(data, ch, sm)) return;
  const int frames = int(data.size() / size_t(ch));
  if (frames < 2) return;
  // A new file beside the others edited, never over the original: "<name> edit <n>.wav".
  Platform& p = app_.platform();
  const std::string base = base_name(sm.sample);
  std::vector<Platform::DirEntry> have;
  p.make_dir("samples/Edited");
  p.list_dir("samples/Edited", have);
  std::string name;
  for (int n = 1;; ++n) {
    name = base + " edit " + std::to_string(n) + ".wav";
    bool taken = false;
    for (const auto& e : have) taken = taken || e.name == name;
    if (!taken) break;
  }
  const std::string path = "samples/Edited/" + name;
  if (!p.write_file(path.c_str(), encode_wav16_channels(data.data(), frames, kRate, ch))) {
    app_.message("Couldn't save " + name);
    return;
  }
  change_track([&](Track& tr) {
    tr.sampler.sample = path;
    tr.sampler.start = sm.start, tr.sampler.end = sm.end;
    tr.sampler.loop_start = sm.loop_start, tr.sampler.loop_end = sm.loop_end;
  });
  sample_tick();  // the copy shown
  app_.message(std::string(what) + ": " + name);
  if (preview_pitch_ >= 0) start_preview();
}

// --- Input --------------------------------------------------------------------------------------

void InstrumentView::sample_input() {
  const InputTracker& in = app_.input();
  if (!edit_sample_) return close_sample_editor();
  const std::vector<int> marks = marks_shown();
  if (std::find(marks.begin(), marks.end(), mark_sel_) == marks.end()) mark_sel_ = kMarkStart;
  if (in.pressed(kB) && !in.held(kA)) return close_sample_editor();
  if (in.pressed(kX)) return sample_panel();
  if (in.pressed(kY)) preview_pitch_ >= 0 ? stop_preview() : start_preview();
  if (in.pressed(kA)) mark_a_down_ = true;
  const int step = in.pressed_or_repeat(kRight) ? 1 : in.pressed_or_repeat(kLeft) ? -1 : 0;
  if (in.held(kA)) {
    // A held + Left/Right: the point, a pixel a step (finer zoomed in), ten with R. With L,
    // exactly a sample (ten with R), not snapped. One undo step.
    if (step) {
      if (!mark_moving_) app_.history().begin_group(), mark_moving_ = true;
      const bool exact = in.held(kL);
      const int by = (exact ? 1 : std::max(1, int(std::lround(view_fpp_)))) * (in.held(kR) ? 10 : 1);
      set_mark(mark_sel_, mark_frame(mark_sel_) + step * by, step, exact);
      show_frames(mark_frame(mark_sel_), mark_frame(mark_sel_));
    }
  } else if (step && (in.held(kL) || in.held(kR))) {
    zoom_edit(step > 0 ? 0.5f : 2.0f, -1);
  } else if (step) {
    const int i = int(std::find(marks.begin(), marks.end(), mark_sel_) - marks.begin());
    mark_sel_ = marks[size_t(std::max(0, std::min(int(marks.size()) - 1, i + step)))];
    show_frames(mark_frame(mark_sel_), mark_frame(mark_sel_));
  }
  if (in.pressed_or_repeat(kUp)) zoom_edit(0.5f, -1);
  if (in.pressed_or_repeat(kDown)) zoom_edit(2.0f, -1);
  if (in.released(kA) && mark_a_down_) {
    mark_a_down_ = false;
    if (mark_moving_) {
      app_.history().end_group();
      mark_moving_ = false;
      start_preview();  // heard as it is now
    }
    app_.invalidate(app_.content_rect());
  }
}

void InstrumentView::sample_panel() {
  std::vector<InspectorField> fields;
  auto sm = [this]() -> const SamplerSettings& { return app_.project().tracks[size_t(app_.track())].sampler; };
  fields.push_back({"Loop", [sm] { return format_param(kParamLoopMode, float(sm().loop)); },
                    [this, sm](int step, bool) {
                      const int now = int(sm().loop), next = std::max(0, std::min(2, now + step));
                      if (next == now) return;
                      const int a = mark_frame(kMarkStart), b = mark_frame(kMarkEnd);
                      const int frames = edit_sample_ ? edit_sample_->frames : 1;
                      change_track([next, a, b, frames](Track& tr) {
                        tr.sampler.loop = LoopMode(next);
                        // A loop starts inside Start and End.
                        const int la = frame_of(tr.sampler.loop_start, frames), lb = frame_of(tr.sampler.loop_end, frames);
                        if (la < a || la >= b) tr.sampler.loop_start = stored(a, frames);
                        if (lb > b || lb <= a) tr.sampler.loop_end = stored(b, frames);
                      });
                      app_.invalidate(app_.content_rect());
                    }});
  fields.push_back({"Find a loop",
                    [this] {
                      const bool same = loops_for_ == edit_sample_.get() && loops_from_ == mark_frame(kMarkStart) &&
                                        loops_to_ == mark_frame(kMarkEnd);
                      if (!same) return std::string("press A");
                      if (loops_found_.empty()) return std::string("none found");
                      return std::to_string(loops_found_.size()) + " found: A for the next";
                    },
                    nullptr,
                    [this] {
                      app_.close_inspector();
                      find_loop();
                      app_.invalidate(app_.content_rect());
                    }});
  fields.push_back({"Crossfade",
                    [sm] {
                      if (sm().loop != LoopMode::Forward) return std::string("(Forward loops)");
                      return format_param(kParamLoopCrossfade, sm().loop_xfade);
                    },
                    [this, sm](int step, bool coarse) {
                      if (sm().loop != LoopMode::Forward) return;
                      const float v = std::max(0.0f, std::min(500.0f, sm().loop_xfade + step * (coarse ? 50.0f : 5.0f)));
                      change_track([v](Track& tr) { tr.sampler.loop_xfade = v; });
                      if (preview_pitch_ >= 0) start_preview();
                    }});
  fields.push_back({"Edited copies", nullptr, nullptr, nullptr, true});
  fields.push_back({"Normalize", [] { return std::string("press A"); }, nullptr, [this] {
                      app_.close_inspector();
                      edit_copy("Normalized", [this](std::vector<float>& d, int, SamplerSettings&) {
                        float peak = 0;
                        for (float v : d) peak = std::max(peak, std::fabs(v));
                        if (peak < 1e-6f) {
                          app_.message("The sample is silent");
                          return false;
                        }
                        const float g = 0.966f / peak;  // -0.3 dB
                        if (std::fabs(g - 1) < 0.002f) {
                          app_.message("Already normalized");
                          return false;
                        }
                        for (float& v : d) v *= g;
                        return true;
                      });
                    }});
  fields.push_back({"Crop to Start and End", [] { return std::string("press A"); }, nullptr, [this] {
                      app_.close_inspector();
                      const int a = mark_frame(kMarkStart), b = mark_frame(kMarkEnd);
                      const int la = mark_frame(kMarkLoopStart), lb = mark_frame(kMarkLoopEnd);
                      edit_copy("Cropped", [this, a, b, la, lb](std::vector<float>& d, int ch, SamplerSettings& m) {
                        const int frames = int(d.size()) / ch;
                        if (a <= 0 && b >= frames) {
                          app_.message("Start and End are the whole sample");
                          return false;
                        }
                        d = std::vector<float>(d.begin() + size_t(a) * size_t(ch), d.begin() + size_t(b) * size_t(ch));
                        const int n = b - a;
                        m.start = 0, m.end = 1;
                        m.loop_start = stored(std::max(0, la - a), n);
                        m.loop_end = stored(std::min(n, lb - a), n);
                        return true;
                      });
                    }});
  auto fade_value = [](int ms) { return std::to_string(ms) + " ms: press A"; };
  fields.push_back({"Fade in from Start", [this, fade_value] { return fade_value(fade_in_ms_); },
                    [this](int step, bool) { fade_in_ms_ = step_fade(fade_in_ms_, step); },
                    [this] {
                      app_.close_inspector();
                      const int a = mark_frame(kMarkStart), b = mark_frame(kMarkEnd);
                      const int len = std::min(b - a, fade_in_ms_ * kRate / 1000);
                      edit_copy("Faded in", [a, len](std::vector<float>& d, int ch, SamplerSettings&) {
                        for (int i = 0; i < len; ++i) {
                          const float s = std::sin(1.5707963f * float(i) / float(len)), g = s * s;
                          for (int c = 0; c < ch; ++c) d[size_t((a + i) * ch + c)] *= g;
                        }
                        return len > 0;
                      });
                    }});
  fields.push_back({"Fade out to End", [this, fade_value] { return fade_value(fade_out_ms_); },
                    [this](int step, bool) { fade_out_ms_ = step_fade(fade_out_ms_, step); },
                    [this] {
                      app_.close_inspector();
                      const int a = mark_frame(kMarkStart), b = mark_frame(kMarkEnd);
                      const int len = std::min(b - a, fade_out_ms_ * kRate / 1000);
                      edit_copy("Faded out", [b, len](std::vector<float>& d, int ch, SamplerSettings&) {
                        for (int i = 0; i < len; ++i) {
                          const float s = std::sin(1.5707963f * float(i) / float(len)), g = s * s;
                          for (int c = 0; c < ch; ++c) d[size_t((b - 1 - i) * ch + c)] *= g;
                        }
                        return len > 0;
                      });
                    }});
  app_.open_inspector("Sample", std::move(fields));
}

std::vector<Hint> InstrumentView::sample_hints() const {
  return {{"Left/Right", "point"}, {"Y", preview_pitch_ >= 0 ? "stop" : "listen"}, {"X", "sample settings"},
          {"A+Left/Right", "move (+L exact)"}, {"Up/Down", "zoom"},                          {"B", "back"}};
}

// --- The pointer ---------------------------------------------------------------------------------

void InstrumentView::pointer_sample(const Gesture& g) {
  if (!edit_sample_ || pointer_edit_view(g)) return;
  const bool on_wave = edit_wave_.contains(g.start_x, g.start_y);
  auto mark_near = [&](int x) {
    const int reach = std::max(4, int(app_.u(8)));
    int best = -1, best_d = reach + 1;
    for (int m : marks_shown()) {
      const int d = std::abs(x_of_frame(mark_frame(m)) - x);
      if (d < best_d || (d == best_d && m == mark_sel_)) best = m, best_d = d;
    }
    return best;
  };
  switch (g.kind) {
    case Gesture::Tap:
      if (!on_wave) return;
      if (const int m = mark_near(g.x); m >= 0) mark_sel_ = m;
      else preview_pitch_ >= 0 ? stop_preview() : start_preview();
      app_.invalidate(app_.content_rect());
      return;
    case Gesture::DragStart:
      if (!on_wave) return;
      drag_mark_ = mark_near(g.start_x);
      if (drag_mark_ >= 0) {
        mark_sel_ = drag_mark_;
        app_.history().begin_group();
      } else {
        drag_mark_ = -2;  // panning
      }
      return;
    case Gesture::Drag:
      if (drag_mark_ >= 0) {
        set_mark(drag_mark_, frame_at_x(g.x), g.dx > 0 ? 1 : g.dx < 0 ? -1 : 0);
        app_.invalidate(app_.content_rect());
      } else if (drag_mark_ == -2) {
        pan_edit(g.dx);
      }
      return;
    case Gesture::DragEnd:
    case Gesture::Cancel:
      if (drag_mark_ >= 0) {
        app_.history().end_group();
        if (g.kind == Gesture::DragEnd) start_preview();
      }
      drag_mark_ = -1;
      app_.invalidate(app_.content_rect());
      return;
    default:
      return;
  }
}

// --- Drawing ------------------------------------------------------------------------------------

void InstrumentView::draw_sample_editor(Canvas& c, const Rect& r) {
  const Theme& th = app_.theme();
  c.fill(r, th.background);
  if (!edit_sample_) return;
  const Track& t = app_.project().tracks[size_t(app_.track())];
  const SamplerSettings& sm = t.sampler;
  const Color col = app_.track_colour(app_.track());
  const bool loop = sm.loop != LoopMode::Off;
  const int a = mark_frame(kMarkStart), b = mark_frame(kMarkEnd);
  const int la = mark_frame(kMarkLoopStart), lb = mark_frame(kMarkLoopEnd);
  const Font& fs = Font::get(FontFace::CondensedSemiBold, app_.u(kSmall));

  // Heading: the sample, then the chosen point and how long what it bounds lasts.
  char info[128];
  const int at = mark_frame(mark_sel_);
  if (mark_sel_ == kMarkLoopStart || mark_sel_ == kMarkLoopEnd)
    std::snprintf(info, sizeof info, "%s at %.3f s,  the loop %s long", mark_name(mark_sel_), double(at) / kRate,
                  length_text(double(lb - la) / kRate).c_str());
  else
    std::snprintf(info, sizeof info, "%s at %.3f s,  plays %s", mark_name(mark_sel_), double(at) / kRate,
                  length_text(double(b - a) / kRate).c_str());
  draw_edit_heading(c, r, "EDIT SAMPLE", info);

  // With a loop point chosen, the tuner takes the bottom of the screen.
  const bool tuner = loop && (mark_sel_ == kMarkLoopStart || mark_sel_ == kMarkLoopEnd);
  const int tuner_h = tuner ? r.h * 28 / 100 : 0;
  layout_edit(r, tuner_h);
  draw_edit_overview(c, a, b, loop ? std::vector<int>{la, lb} : std::vector<int>{});
  const Rect& wave = edit_wave_;
  c.fill(wave, th.panel);
  if (loop) {  // the loop shaded, and where a crossfade blends
    const int x0 = std::max(wave.x, x_of_frame(la)), x1 = std::min(wave.right(), x_of_frame(lb));
    if (x1 > x0) c.fill(Rect{x0, wave.y, x1 - x0, wave.h}, col.with_alpha(40));
    if (sm.loop == LoopMode::Forward && sm.loop_xfade > 0) {
      const int xf = std::min({int(sm.loop_xfade * kRate / 1000), lb - la, la});
      const int f0 = std::max(wave.x, x_of_frame(lb - xf)), f1 = std::min(wave.right(), x_of_frame(lb));
      if (f1 > f0) c.fill(Rect{f0, wave.y, f1 - f0, int(app_.u(6))}, col);
    }
  }
  draw_edit_wave(c, a, b, col);

  // The points: a line and a tab, the chosen one in the track's colour. Start and Loop start have
  // their tab to the right of the line, Loop end and End to the left.
  const int tab_h = int(app_.u(18)), mw = std::max(2, int(app_.u(1.5f)));
  const std::vector<int> marks = marks_shown();
  for (int pass = 0; pass < 2; ++pass)  // the chosen one last, over the others
    for (int m : marks) {
      const bool chosen = m == mark_sel_;
      if (chosen != (pass == 1)) continue;
      const int x = x_of_frame(mark_frame(m));
      if (x < wave.x - 1 || x > wave.right() + 1) continue;
      const Color mc = chosen ? col : m == kMarkStart || m == kMarkEnd ? th.text : th.text_secondary;
      c.fill(Rect{x - (chosen ? mw / 2 : 0), wave.y - tab_h, chosen ? 2 * mw : mw, wave.h + tab_h}, mc);
      const std::string lab = caps(chosen ? mark_name(m) : m == kMarkStart ? "S" : m == kMarkEnd ? "E" : "L");
      const int tw = int(fs.measure(lab.c_str(), app_.u(kCapsSpacing))) + int(app_.u(8));
      const bool right = m == kMarkStart || m == kMarkLoopStart;
      const Rect tab{right ? x : x - tw, wave.y - tab_h, tw, tab_h};
      c.fill(tab, mc);
      c.text(fs, tab.x + app_.u(4), fs.baseline_in(tab.y, tab.h), lab.c_str(), th.background, app_.u(kCapsSpacing));
    }

  // Where the preview has got to (at the sample's own pitch: the loop as the engine plays it).
  if (preview_pitch_ >= 0 && !sm.reverse) {
    double pos = a + double(app_.platform().micros() - preview_us_) / 1e6 * kRate;
    bool shown = true;
    if (loop && pos >= lb && lb > la) {
      const double len = lb - la, d = pos - lb;
      if (sm.loop == LoopMode::Forward) pos = la + std::fmod(d, len);
      else {
        const double m = std::fmod(d, 2 * len);
        pos = m < len ? lb - m : la + (m - len);
      }
    } else if (!loop && pos >= b) {
      shown = false;
    }
    const int x = x_of_frame(pos);
    if (shown && x >= wave.x && x < wave.right()) c.fill(Rect{x, wave.y, std::max(1, int(app_.u(1))), wave.h}, th.text);
  }
  c.stroke_rect(wave, 1, th.divider);
  draw_edit_ruler(c);
  if (tuner) {
    const int pad = int(app_.u(12)), top = wave.bottom() + int(app_.u(22)) + int(app_.u(6));
    tuner_ = Rect{r.x + pad, top, r.w - 2 * pad, r.bottom() - pad - top};
    draw_loop_tuner(c, tuner_, la, lb);
  } else {
    tuner_ = Rect{};
  }
}

// The loop tuner: the frames going into Loop end on the left, the frames from Loop start on the
// right, joined at the seam in the middle, which is what the loop plays. Faintly, on the right,
// what follows Loop end in the sample: the closer the two lines, the smoother the loop.
void InstrumentView::draw_loop_tuner(Canvas& c, const Rect& r, int la, int lb) {
  const Theme& th = app_.theme();
  if (!edit_sample_ || r.h < int(app_.u(30))) return;
  const SampleData& s = *edit_sample_;
  const Color col = app_.track_colour(app_.track());
  const Font& fs = Font::get(FontFace::CondensedSemiBold, app_.u(kSmall));
  c.fill(r, th.panel);
  const int lab_h = int(app_.u(18));
  c.text(fs, r.x + app_.u(6), fs.baseline_in(r.y, lab_h), caps("Loop tuner:  end  |  start").c_str(), th.text_secondary,
         app_.u(kCapsSpacing));
  const Rect w{r.x, r.y + lab_h, r.w, r.h - lab_h};
  const int mid_x = w.x + w.w / 2, mid_y = w.y + w.h / 2;
  // As zoomed as the waveform, but never more than 10 ms each side.
  const double fpp = std::max(0.25, std::min(view_fpp_, kRate / 100.0 / std::max(1, w.w / 2)));
  // Scaled to what it shows, so that a quiet tail is as easy to match as a loud one.
  float peak = 0.05f;
  for (double f = lb - w.w / 2 * fpp; f < lb + w.w / 2 * fpp; f += std::max(1.0, fpp)) peak = std::max(peak, std::fabs(level(s, int(f))));
  for (double f = la; f < la + w.w / 2 * fpp; f += std::max(1.0, fpp)) peak = std::max(peak, std::fabs(level(s, int(f))));
  const float amp = (w.h / 2 - 2) / std::min(1.0f, peak * 1.1f);
  auto value = [&](double f) {
    const int i = int(std::floor(f));
    if (i < 0 || i + 1 >= s.frames) return 0.0f;
    const double u = f - i;
    return float(level(s, i) * (1 - u) + level(s, i + 1) * u);
  };
  auto y_of = [&](float v) { return mid_y - int(std::max(-1.0f, std::min(1.0f, v * amp / (w.h / 2 - 2))) * (w.h / 2 - 2)); };
  auto line = [&](auto frame_at, int x0, int x1, Color lc) {
    int last = -1;
    for (int x = x0; x < x1; ++x) {
      const double f = frame_at(x);
      int y0, y1;
      if (fpp >= 1) {
        float lo = 1, hi = -1;
        for (int i = int(f); i < int(f + fpp); ++i) {
          const float v = value(i);
          lo = std::min(lo, v), hi = std::max(hi, v);
        }
        y0 = y_of(hi), y1 = y_of(lo);
      } else {
        const int y = y_of(value(f));
        if (last < 0) last = y;
        y0 = std::min(last, y), y1 = std::max(last, y);
        last = y;
      }
      c.vline(x, y0, y1 + 1, lc);
    }
  };
  c.hline(w.x, w.right(), mid_y, th.divider);
  line([&](int x) { return lb + (x - mid_x) * fpp; }, mid_x, w.right(), th.grid_bar);  // after Loop end, unplayed
  line([&](int x) { return lb + (x - mid_x) * fpp; }, w.x, mid_x, col);                // into Loop end
  line([&](int x) { return la + (x - mid_x) * fpp; }, mid_x, w.right(), col);          // from Loop start
  c.fill(Rect{mid_x, w.y, std::max(1, int(app_.u(1))), w.h}, th.text);
  c.stroke_rect(r, 1, th.divider);
}

}  // namespace twill
