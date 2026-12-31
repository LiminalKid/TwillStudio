#include "app/PianoRollView.h"
#include "app/Paper.h"

#include <algorithm>
#include <limits>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "app/ArrangementView.h"
#include "app/PianoKeys.h"

namespace twill {

namespace {

struct Snap {
  Tick ticks;
  const char* name;
};
// Coarse to fine. Zooming steps through these. The first is the song's bar (snap()).
const Snap kSnaps[] = {{0, "1 bar"}, {1920, "1/2"},  {960, "1/4"},   {640, "1/4 T"},
                       {480, "1/8"},    {320, "1/8 T"}, {240, "1/16"},  {160, "1/16 T"},
                       {120, "1/32"},   {60, "1/64"}};
constexpr int kNumSnaps = int(sizeof kSnaps / sizeof kSnaps[0]);
constexpr Tick kSixteenth = kTicksPerQuarter / 4;

// " +30 ticks" for whatever is left below a sixteenth, else nothing.
std::string tick_rest(Tick t) {
  const Tick rest = t % kSixteenth;
  return rest ? " +" + std::to_string(rest) + " ticks" : std::string();
}

// A position in a clip: bar.beat.sixteenth, all from 1 (beats of the song's time signature; a
// sixteenth within the beat), then any ticks off the sixteenth.
std::string format_position(const Project& p, Tick t) {
  const Tick bar = p.bar_ticks(), beat = p.beat_ticks();
  char b[32];
  std::snprintf(b, sizeof b, "%d.%d.%d", int(t / bar) + 1, int(t % bar / beat) + 1, int(t % beat / kSixteenth) + 1);
  return b + tick_rest(t);
}

// A length in sixteenths, then any ticks over.
std::string format_length(Tick t) { return std::to_string(t / kSixteenth) + "/16" + tick_rest(t); }

// To the nearest multiple of `grid`.
Tick round_to(Tick t, Tick grid) { return (t + grid / 2) / grid * grid; }

// Snaps a note's start and length to the grid, keeping it inside the clip.
void snap_note(Note& n, Tick grid, Tick clip_length) {
  n.start = std::min(round_to(n.start, grid), std::max<Tick>(0, (clip_length - 1) / grid * grid));
  n.length = std::max(grid, round_to(n.length, grid));
  n.length = std::min(n.length, clip_length - n.start);
}

const char* const kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
std::string note_name(int pitch) { return std::string(kNoteNames[pitch % 12]) + std::to_string(pitch / 12 - 1); }

bool contains(const std::vector<uint32_t>& v, uint32_t id) {
  return std::find(v.begin(), v.end(), id) != v.end();
}

}  // namespace

Tick PianoRollView::snap() const {
  return kSnaps[snap_index_].ticks ? kSnaps[snap_index_].ticks : app_.project().bar_ticks();
}

PianoRollView::Layout PianoRollView::layout() const {
  const Rect c = app_.content_rect();
  Layout l;
  const Track& tr = app_.project().tracks[size_t(app_.track())];
  const bool kit = tr.instrument == InstrumentType::Sampler && tr.sampler.mode == SamplerMode::Kit;
  const int ruler_h = int(app_.u(22)), keys_w = int(app_.u(kit ? 92 : 52));
  const int lane_h = lane_ >= 0 ? int(app_.u(70)) : 0;
  l.ruler = Rect{c.x + keys_w, c.y, c.w - keys_w, ruler_h};
  l.keys = Rect{c.x, c.y + ruler_h, keys_w, c.h - ruler_h - lane_h};
  l.grid = Rect{c.x + keys_w, c.y + ruler_h, c.w - keys_w, c.h - ruler_h - lane_h};
  if (lane_h) {
    l.lane = Rect{l.grid.x, l.grid.bottom(), l.grid.w, lane_h};
    l.lane_label = Rect{c.x, l.grid.bottom(), keys_w, lane_h};
  }
  l.row_h = int(app_.u(kit ? 16 : 13));  // a kit's rows are taller, for its names
  l.cell_w = int(app_.u(22));
  return l;
}

int PianoRollView::tick_x(const Layout& l, Tick t) const {
  return l.grid.x + int(int64_t(t - scroll_) * l.cell_w / snap());
}

namespace {
bool kit_track(const Track& t) {
  return t.instrument == InstrumentType::Sampler && t.sampler.mode == SamplerMode::Kit;
}
std::string slot_label(const Track& t, int pitch) {
  const int i = pitch - kKitFirstNote;
  if (i < 0 || i >= kKitSlots || t.sampler.kit[i].sample.empty()) return std::to_string(i + 1);
  std::string name = t.sampler.kit[i].sample;
  name = name.substr(name.find_last_of('/') + 1);
  name = name.substr(0, name.find_last_of('.'));
  // Factory names start with a number ("05 Hat closed"); the row shows the name.
  if (name.size() > 3 && std::isdigit(static_cast<unsigned char>(name[0])) && name[2] == ' ') name = name.substr(3);
  return name;
}
}  // namespace

void PianoRollView::rebuild_rows() {
  const Project& p = app_.project();
  const Clip* clip = app_.open_clip();
  rows_.clear();
  // Kits: one row per slot (drum mode), first slot at the bottom.
  if (kit_track(p.tracks[size_t(app_.track())])) {
    for (int pitch = kKitFirstNote + kKitSlots - 1; pitch >= kKitFirstNote; --pitch) rows_.push_back(pitch);
    return;
  }
  for (int pitch = 127; pitch >= 0; --pitch) {
    bool keep = !fold_ || in_scale(pitch, p.key, p.scale);
    if (!keep && clip)
      for (const Note& n : clip->notes)
        if (n.pitch == pitch) keep = true;
    if (keep) rows_.push_back(pitch);
  }
}

int PianoRollView::row_of(int pitch) const {
  for (size_t i = 0; i < rows_.size(); ++i)
    if (rows_[i] == pitch) return int(i);
  return -1;
}

int PianoRollView::shifted_pitch(int pitch, int rows, bool octave) const {
  if (octave) return std::max(0, std::min(127, pitch + 12 * rows));
  int r = row_of(pitch);
  if (r < 0) {  // not on a row (folded away): find the nearest row below
    r = 0;
    while (r < int(rows_.size()) - 1 && rows_[size_t(r)] > pitch) ++r;
  }
  r = std::max(0, std::min(int(rows_.size()) - 1, r - rows));  // up the screen is a lower index
  return rows_[size_t(r)];
}

const Note* PianoRollView::note_under_cursor() const {
  const Clip* clip = app_.open_clip();
  if (!clip) return nullptr;
  // A note nudged off the grid belongs to the grid line nearest its start (the one "12 ms late" is
  // measured from), so the note the cursor is on is the one nearest it among those; failing that,
  // any note overlapping the cursor's cell, the one starting latest (a long note held over it).
  const Tick s = snap(), cell_end = cursor_ + s;
  const Note* own = nullptr;
  const Note* over = nullptr;
  for (const Note& n : clip->notes) {
    if (n.pitch != cursor_pitch_) continue;
    if ((n.start + s / 2) / s * s == cursor_) {
      const Tick d = n.start > cursor_ ? n.start - cursor_ : cursor_ - n.start;
      if (!own || d < (own->start > cursor_ ? own->start - cursor_ : cursor_ - own->start)) own = &n;
    } else if (n.start < cell_end && cursor_ < n.start + n.length) {
      if (!over || n.start > over->start) over = &n;
    }
  }
  return own ? own : over;
}

std::vector<uint32_t> PianoRollView::targets(bool selection_first) {
  const Clip* clip = app_.open_clip();
  if (!clip) return {};
  std::vector<uint32_t> sel;
  for (uint32_t id : selection_)
    if (clip->find(id)) sel.push_back(id);
  selection_ = sel;
  const Note* n = note_under_cursor();
  if (!sel.empty() && (selection_first || !n || contains(sel, n->id))) return sel;
  if (n) return {n->id};
  return {};
}

void PianoRollView::keep_cursor_visible(const Layout& l) {
  const Tick s = snap();
  const Tick visible = std::max<Tick>(s, Tick(int64_t(l.grid.w / l.cell_w) * s));
  if (cursor_ < scroll_) scroll_ = cursor_ / s * s;
  if (cursor_ + s > scroll_ + visible) scroll_ = (cursor_ + s - visible + s - 1) / s * s;
  if (scroll_ < 0) scroll_ = 0;
  const int visible_rows = std::max(1, l.grid.h / l.row_h);
  int r = row_of(cursor_pitch_);
  if (r < 0) {
    cursor_pitch_ = shifted_pitch(cursor_pitch_, 0, false);
    r = row_of(cursor_pitch_);
  }
  if (r < top_row_) top_row_ = r;
  if (r >= top_row_ + visible_rows) top_row_ = r - visible_rows + 1;
  top_row_ = std::max(0, std::min(top_row_, int(rows_.size()) - visible_rows));
}

void PianoRollView::set_lane_focus(bool on) {
  if (on && lane_ < 0) lane_ = 0;  // show the velocity lane if none is shown
  lane_focus_ = on;
  if (!on) clamp_cursor();  // off the clip's end line, which only the lane strip has
  app_.invalidate(app_.content_rect());
}

std::vector<int> PianoRollView::lane_options(bool with_off) const {
  std::vector<int> out;
  if (with_off) out.push_back(-1);
  out.push_back(0);
  const Clip* clip = app_.open_clip();
  const std::vector<ParamId> all = automatable_params(app_.project().tracks[size_t(app_.track())]);
  for (ParamId pid : all)
    if (clip && clip->lane(pid) && !clip->lane(pid)->points.empty()) out.push_back(int(pid));
  for (ParamId pid : all)
    if (std::find(out.begin(), out.end(), int(pid)) == out.end()) out.push_back(int(pid));
  return out;
}

std::string PianoRollView::lane_name() const {
  if (lane_ == 0) return "Velocity";
  return param_name(app_.project().tracks[size_t(app_.track())], ParamId(lane_));
}

void PianoRollView::lane_range(float& lo, float& hi) const {
  if (lane_ == 0) {
    lo = 1, hi = 127;
    return;
  }
  const ParamInfo* info = param_info(ParamId(lane_));
  lo = info ? info->min : 0;
  hi = info ? info->max : 1;
}

// --- Motion recording ------------------------------------------------------------------------

bool PianoRollView::play_tick(Tick& ct) const {
  const Placement* pl = app_.open_placement();
  const Clip* clip = app_.open_clip();
  if (!app_.engine().playing() || !pl || !clip || clip->length <= 0) return false;
  const Tick pos = app_.engine().position();
  if (pos < pl->start || pos >= pl->start + pl->length) return false;
  ct = (pos - pl->start + pl->offset) % clip->length;
  return true;
}

bool PianoRollView::motion_record() {
  const InputTracker& in = app_.input();
  Clip* clip = app_.open_clip();
  // Only while R3 (the right stick pressed in) is held: the stick's height is the value, from the
  // bottom of the setting's range to the top, the middle when it's centred.
  if (!in.held(kR3) || !lane_focus_) {
    end_take();
    return false;
  }
  Tick ct = 0;
  if (lane_ <= 0 || !clip || !play_tick(ct)) {
    end_take();
    if (in.pressed(kR3))
      app_.message(lane_ <= 0 ? "Choose a setting to record (Y+Left/Right)" : "Press Start to record");
    return false;
  }
  const ParamId id = ParamId(lane_);
  const uint64_t now = app_.platform().micros();
  if (!take_.on) {
    const Lane* lane = clip->lane(id);
    if (!lane && clip->lanes.size() >= size_t(kMaxLanesPerClip)) {
      if (in.pressed(kR3)) app_.message("Up to 8 lanes per clip");
      return true;
    }
    take_ = Take();
    take_.on = true;
    take_.clip = clip->id;
    take_.track = app_.track();
    take_.param = id;
    if (lane) take_.base = lane->points;
    take_.value = lane && !lane->points.empty() ? lane->value_at(ct) : app_.project().track_param(app_.track(), id);
    take_.commit_us = now;
    take_.runs.emplace_back();
    app_.history().begin_group();
  }
  // The value where the stick is: stepped and whole-number settings land on their steps.
  float lo, hi;
  lane_range(lo, hi);
  const float y = std::max(-1.0f, std::min(1.0f, in.stick_raw(3)));
  float v = lo + (y + 1) * 0.5f * (hi - lo);
  const ParamInfo* info = param_info(id);
  const Track& tr = app_.project().tracks[size_t(take_.track)];
  if (info && info->integer) v = std::round(v);
  else v = step_track_param(tr, id, v, 0, false, 0.02f);
  take_.value = std::max(lo, std::min(hi, v));
  app_.engine().set_live_param(take_.track, id, take_.value);
  // A point at most every 1/64 note; past the loop's end, a new run from its start.
  if (take_.last_tick >= 0 && ct < take_.last_tick) take_.runs.emplace_back();
  std::vector<LanePoint>& cur = take_.runs.back();
  if (cur.empty() || ct - cur.back().tick >= kTicksPerQuarter / 16) cur.push_back(LanePoint{ct, take_.value});
  else cur.back().value = take_.value;
  take_.last_tick = ct;
  if (now - take_.commit_us >= 200000) {
    commit_take(false);
    take_.commit_us = now;
  }
  // The part being written stays in view; the message line says the value.
  cursor_ = ct / snap() * snap();
  keep_cursor_visible(layout());
  app_.message(lane_name() + " " + format_param(id, take_.value));
  app_.invalidate(app_.content_rect());
  return true;
}

namespace {
// The points a run needs: those off the straight line between their neighbours by more than
// `tolerance` (the line from the first point to the last, then each half: Douglas-Peucker).
void thin_run(const std::vector<LanePoint>& in, size_t a, size_t b, float tolerance, std::vector<bool>& keep) {
  if (b <= a + 1) return;
  float worst = 0;
  size_t at = a;
  for (size_t i = a + 1; i < b; ++i) {
    const double f = double(in[i].tick - in[a].tick) / double(std::max<Tick>(1, in[b].tick - in[a].tick));
    const float line = float(in[a].value + (in[b].value - in[a].value) * f);
    const float d = std::fabs(in[i].value - line);
    if (d > worst) worst = d, at = i;
  }
  if (worst <= tolerance) return;
  keep[at] = true;
  thin_run(in, a, at, tolerance, keep);
  thin_run(in, at, b, tolerance, keep);
}
}  // namespace

void PianoRollView::commit_take(bool final) {
  const Clip* clip = app_.project().find_clip(take_.clip);
  if (!clip) return;
  Clip copy = *clip;
  Lane* lane = copy.lane(take_.param);
  if (!lane) {
    if (copy.lanes.size() >= size_t(kMaxLanesPerClip)) return;
    copy.lanes.push_back(Lane{take_.param, {}});
    lane = &copy.lanes.back();
  }
  lane->points = take_.base;
  float lo, hi;
  lane_range(lo, hi);
  for (const std::vector<LanePoint>& run : take_.runs) {
    if (run.empty()) continue;
    // What was there between the run's ends gives way to it.
    const Tick a = run.front().tick, b = run.back().tick;
    lane->points.erase(std::remove_if(lane->points.begin(), lane->points.end(),
                                      [a, b](const LanePoint& p) { return p.tick >= a && p.tick <= b; }),
                       lane->points.end());
    std::vector<bool> keep(run.size(), !final);
    keep.front() = keep.back() = true;
    if (final) thin_run(run, 0, run.size() - 1, 0.012f * (hi - lo), keep);  // just over half a fine step
    for (size_t i = 0; i < run.size(); ++i)
      if (keep[i]) lane->set_point(run[i].tick, run[i].value);
  }
  if (!(copy == *clip)) app_.history().change_clip(copy);
}

void PianoRollView::end_take() {
  if (!take_.on) return;
  commit_take(true);
  app_.history().end_group();
  app_.engine().clear_live_param();
  take_.on = false;
  app_.invalidate(app_.content_rect());
}

void PianoRollView::lane_input(bool recording) {
  const InputTracker& in = app_.input();
  EditHistory& h = app_.history();
  Clip* clip = app_.open_clip();
  if (!clip) return;
  const Tick s = snap();
  const Layout l = layout();
  bool changed = false;
  // The cursor is a cell, one grid step wide, and edits act on every point in it; one more stop
  // past the last cell is the clip's end line, where a point shapes the ramp into the loop.
  const Tick last = std::max<Tick>(0, (clip->length - 1) / s * s);
  const Tick end = lane_ > 0 ? clip->length : last;
  if (in.pressed_or_repeat(kLeft)) cursor_ = cursor_ > last ? last : std::max<Tick>(0, cursor_ - s), changed = true;
  if (in.pressed_or_repeat(kRight)) cursor_ = cursor_ >= last ? end : std::min(last, cursor_ + s), changed = true;
  const bool moved = changed;

  const int step = recording ? 0 : in.pressed_or_repeat(kUp) ? 1 : in.pressed_or_repeat(kDown) ? -1 : 0;
  // A run of up/down presses is one undo step; so is B held, wiping cell after cell.
  if (!recording && (in.pressed(kUp) || in.pressed(kDown)) && !lane_group_open_) {
    h.begin_group();
    lane_group_open_ = true;
  }
  if (lane_group_open_ && !in.held(kUp) && !in.held(kDown)) {
    h.end_group();
    lane_group_open_ = false;
  }
  if (wiped_ >= 0 && !in.held(kB)) {
    h.end_group();
    wiped_ = -1;
  }
  const bool coarse = in.held(kR);
  if (lane_ == 0) {
    // Velocity of the notes that start in the cursor's cell.
    if (step || in.pressed(kB))
      for (const Note& n : std::vector<Note>(clip->notes))
        if (n.start >= cursor_ && n.start < cursor_ + s) {
          Note copy = n;
          copy.velocity = in.pressed(kB) ? 100 : uint8_t(std::max(1, std::min(127, n.velocity + step * (coarse ? 16 : 4))));
          h.change_note(clip->id, copy);
          changed = true;
        }
  } else {
    const ParamId id = ParamId(lane_);
    const Track& tr = app_.project().tracks[size_t(app_.track())];
    float lo, hi;
    lane_range(lo, hi);
    const bool at_end = cursor_ >= clip->length;
    const Tick cell_to = at_end ? std::numeric_limits<Tick>::max() : std::min(cursor_ + s, clip->length);
    auto in_cell = [&](const LanePoint& p) { return p.tick >= cursor_ && p.tick < cell_to; };
    const bool wipe = in.pressed(kB) || (wiped_ >= 0 && moved);
    const bool add = in.pressed(kA);
    if (step || wipe || add) {
      Clip copy = *clip;
      Lane* lane = copy.lane(id);
      if (!lane && (step || add)) {
        if (copy.lanes.size() >= size_t(kMaxLanesPerClip)) {
          app_.message("Up to 8 lanes per clip");
          return;
        }
        copy.lanes.push_back(Lane{id, {}});
        lane = &copy.lanes.back();
      }
      const float here = lane && !lane->points.empty() ? lane->value_at(cursor_) : app_.project().track_param(app_.track(), id);
      bool edited = false;
      if (wipe) {
        if (in.pressed(kB)) {
          h.begin_group();
          wiped_ = 0;
        }
        int n = 0;
        if (lane) {
          const size_t was = lane->points.size();
          lane->points.erase(std::remove_if(lane->points.begin(), lane->points.end(), in_cell), lane->points.end());
          n = int(was - lane->points.size());
          if (lane->points.empty()) copy.lanes.erase(copy.lanes.begin() + (lane - copy.lanes.data()));
        }
        wiped_ += n;
        edited = n > 0;
        app_.message(wiped_ == 0 ? "No points here" : wiped_ == 1 ? "Removed 1 point" : "Removed " + std::to_string(wiped_) + " points");
      } else if (add) {
        if (std::any_of(lane->points.begin(), lane->points.end(), in_cell)) {
          app_.message("There's a point here: Up/Down change it");
        } else {
          // At the end, the clip's first value, so the loop joins up; elsewhere, what plays there.
          const float v = at_end && !lane->points.empty() ? lane->value_at(0) : here;
          lane->set_point(cursor_, v);
          edited = true;
          app_.message((at_end ? "End point " : "Point ") + format_param(id, v));
        }
      } else {
        // Up/Down: every point in the cell a step (curved settings step evenly to the ear), or a
        // new point at the cell's start if it has none.
        bool any = false;
        for (LanePoint& p : lane->points)
          if (in_cell(p)) {
            p.value = std::max(lo, std::min(hi, step_track_param(tr, id, p.value, step, coarse, 0.02f)));
            any = true;
          }
        if (!any) lane->set_point(cursor_, std::max(lo, std::min(hi, step_track_param(tr, id, here, step, coarse, 0.02f))));
        edited = true;
      }
      if (edited) {
        h.change_clip(copy);
        changed = true;
      }
    }
  }
  if (changed || in.pressed(~0u)) {
    keep_cursor_visible(l);
    app_.invalidate(app_.content_rect());
  }
}

void PianoRollView::clamp_cursor() {
  const Clip* clip = app_.open_clip();
  if (!clip || cursor_ < clip->length) return;
  const Tick s = snap();
  cursor_ = std::max<Tick>(0, (clip->length - 1) / s * s);
}

Tick PianoRollView::cursor_song_position() const {
  const Placement* pl = app_.open_placement();
  if (!pl) return 0;
  return std::max<Tick>(pl->start, pl->start + cursor_ - pl->offset);
}

void PianoRollView::select_all() {
  const Clip* clip = app_.open_clip();
  if (!clip) return;
  selection_.clear();
  for (const Note& n : clip->notes) selection_.push_back(n.id);
  app_.message(clip->notes.empty() ? "No notes to select"
                                   : clip->notes.size() == 1 ? "1 note selected"
                                                             : std::to_string(clip->notes.size()) + " notes selected");
  app_.invalidate(app_.content_rect());
}

void PianoRollView::copy() {
  const Clip* clip = app_.open_clip();
  const std::vector<uint32_t> ids = targets(true);
  if (!clip || ids.empty()) {
    app_.message("Nothing to copy: select notes, or put the cursor on one");
    return;
  }
  std::vector<Note>& board = app_.note_clipboard();
  board.clear();
  Tick first = clip->length;
  for (uint32_t id : ids)
    if (const Note* n = clip->find(id)) {
      board.push_back(*n);
      first = std::min(first, n->start);
    }
  for (Note& n : board) n.start -= first;
  app_.message(board.size() == 1 ? "Copied 1 note" : "Copied " + std::to_string(board.size()) + " notes");
}

void PianoRollView::paste() {
  const Clip* clip = app_.open_clip();
  const std::vector<Note>& board = app_.note_clipboard();
  if (!clip) return;
  if (board.empty()) {
    app_.message("Nothing to paste: copy notes first (Select + Y)");
    return;
  }
  const uint32_t cid = clip->id;
  const Tick clip_len = clip->length;
  EditHistory& h = app_.history();
  h.begin_group();
  std::vector<uint32_t> pasted;
  int missed = 0;
  for (Note n : board) {
    n.start += cursor_;
    if (n.start >= clip_len) {
      ++missed;
      continue;
    }
    n.length = std::min(n.length, clip_len - n.start);
    if (uint32_t id = h.add_note(cid, n)) pasted.push_back(id);
  }
  h.end_group();
  selection_ = pasted;
  rebuild_rows();
  std::string msg = pasted.size() == 1 ? "Pasted 1 note" : "Pasted " + std::to_string(pasted.size()) + " notes";
  if (missed) msg += " (" + std::to_string(missed) + " past the clip's end left out)";
  app_.message(msg);
  app_.invalidate_all();
}

void PianoRollView::open_settings() {
  App& app = app_;
  Clip* clip = app.open_clip();
  if (!clip) return;
  const uint32_t cid = clip->id;
  std::vector<InspectorField> fields;
  std::vector<uint32_t> ids = targets(true);
  const bool selected = !selection_.empty();

  if (!ids.empty()) {
    // The selected notes: values shown are the first note's; changes apply to all.
    auto first = [&app, cid, ids]() -> const Note* {
      const Clip* c = app.project().find_clip(cid);
      return c ? c->find(ids.front()) : nullptr;
    };
    auto change_all = [&app, cid, ids](const std::function<void(Note&)>& f) {
      Clip* c = app.project().find_clip(cid);
      if (!c) return;
      app.history().begin_group();
      for (uint32_t id : ids)
        if (const Note* n = c->find(id)) {
          Note copy = *n;
          f(copy);
          app.history().change_note(cid, copy);
        }
      app.history().end_group();
    };
    fields.push_back({"Velocity", [first] { const Note* n = first(); return n ? std::to_string(n->velocity) : std::string("-"); },
                      [change_all](int step, bool coarse) {
                        change_all([&](Note& n) { n.velocity = uint8_t(std::max(1, std::min(127, n.velocity + step * (coarse ? 10 : 1)))); });
                      }});
    fields.push_back({"Probability", [first] { const Note* n = first(); return n ? std::to_string(n->probability) + "%" : std::string("-"); },
                      [change_all](int step, bool coarse) {
                        change_all([&](Note& n) { n.probability = uint8_t(std::max(0, std::min(100, n.probability + step * (coarse ? 10 : 1)))); });
                      }});
    // On a Legato track every touching note glides, whatever its own switch.
    const bool legato = clip->track >= 0 && size_t(clip->track) < app.project().tracks.size() &&
                        app.project().tracks[size_t(clip->track)].instrument == InstrumentType::Macro &&
                        app.project().tracks[size_t(clip->track)].voices == 0;
    if (legato)
      fields.push_back({"Glide", [] { return std::string("Legato: all"); }, [](int, bool) {}});
    else
      fields.push_back({"Glide", [first] { const Note* n = first(); return std::string(n && n->glide ? "On" : "Off"); },
                        [change_all](int, bool) { change_all([](Note& n) { n.glide = !n.glide; }); }});
    // Start and length: an eighth of the grid per step (off the grid), with R a whole grid step.
    const Tick s = snap(), clip_len = clip->length, fine = std::max<Tick>(1, s / 8);
    fields.push_back({"Start", [&app, first] { const Note* n = first(); return n ? format_position(app.project(), n->start) : std::string("-"); },
                      [&app, cid, ids, change_all, s, fine, clip_len](int step, bool coarse) {
                        const Tick by = step * (coarse ? s : fine);
                        // Only if every selected note stays inside the clip.
                        const Clip* c = app.project().find_clip(cid);
                        if (!c) return;
                        for (uint32_t id : ids)
                          if (const Note* n = c->find(id))
                            if (n->start + by < 0 || n->start + n->length + by > clip_len) return;
                        change_all([&](Note& n) { n.start += by; });
                      }});
    fields.push_back({"Length", [first] { const Note* n = first(); return n ? format_length(n->length) : std::string("-"); },
                      [change_all, s, fine, clip_len](int step, bool coarse) {
                        const Tick by = step * (coarse ? s : fine);
                        change_all([&](Note& n) { n.length = std::max(fine, std::min<Tick>(clip_len - n.start, n.length + by)); });
                      }});
    fields.push_back({"Transform", [] { return std::string("press A"); }, nullptr, [this, cid, ids] { open_randomize(cid, ids); }});
    fields.back().opens = true;
    fields.push_back({"Snap to grid", [] { return std::string("press A"); }, nullptr,
                      [change_all, s, clip_len, &app] {
                        change_all([&](Note& n) { snap_note(n, s, clip_len); });
                        app.message("Snapped to the grid");
                      }});
    fields.push_back({"Copy", [] { return std::string("press A (or Select + Y)"); }, nullptr, [this, &app] {
                        copy();
                        app.close_inspector();
                      }});
    fields.push_back({"Cut", [] { return std::string("press A"); }, nullptr, [this, &app, cid, ids] {
                        copy();
                        app.history().begin_group();
                        for (uint32_t id : ids) app.history().remove_note(cid, id);
                        app.history().end_group();
                        selection_.clear();
                        app.close_inspector();
                      }});
    // Parameter locks: this note's own value for a setting ("-" when it follows the track).
    const int track = app.track();
    for (ParamId pid : automatable_params(app.project().tracks[size_t(track)])) {
      if (pid >= 100) continue;  // mixer and effect settings aren't per note
      fields.push_back({"Lock: " + param_name(app.project().tracks[size_t(track)], pid),
                        [first, pid, &app, track] {
                          const Note* n = first();
                          const ParamLock* lk = n ? n->lock(pid) : nullptr;
                          return lk ? format_track_param(app.project().tracks[size_t(track)], pid, lk->value) : std::string("-");
                        },
                        [&app, cid, ids, pid, track](int step, bool coarse) {
                          Clip* c = app.project().find_clip(cid);
                          if (!c) return;
                          app.history().begin_group();
                          bool full = false;
                          for (uint32_t id : ids)
                            if (const Note* n = c->find(id)) {
                              Note copy = *n;
                              const ParamLock* lk = copy.lock(pid);
                              const float from = lk ? lk->value : app.project().track_param(track, pid);
                              const float v = step_track_param(app.project().tracks[size_t(track)], pid, from, step, coarse, 0.01f);
                              if (!copy.set_lock(pid, v)) full = true;
                              else app.history().change_note(cid, copy);
                            }
                          app.history().end_group();
                          if (full) app.message("Up to 4 locks per note");
                        }});
    }
    fields.push_back({"Clear locks", [] { return std::string("press A"); }, nullptr,
                      [change_all, &app] {
                        change_all([](Note& n) {
                          while (n.num_locks) n.clear_lock(n.locks[0].id);
                        });
                        app.message("Locks cleared");
                      }});
    // Says which it is: the selection, or the one note under the cursor.
    std::string title;
    if (selected) title = std::to_string(ids.size()) + (ids.size() == 1 ? " selected note" : " selected notes");
    else if (const Note* n = first()) title = "Note " + note_name(n->pitch);
    else title = "Note";
    app.open_inspector(title, std::move(fields));
    return;
  }
  open_clip_settings();
}

// Where a note starts, against the grid: "On the grid", "12 ms late", "8 ms early".
std::string PianoRollView::nudge_text(Tick start) const {
  const Tick s = snap();
  const Tick off = start - (start + s / 2) / s * s;
  const double ms = double(off) * 60000.0 / (double(app_.project().tempo) * double(kTicksPerQuarter));
  const long r = std::lround(ms);
  if (off == 0) return "On the grid";
  if (r == 0) return off > 0 ? "Just late" : "Just early";
  return std::to_string(r > 0 ? r : -r) + (r > 0 ? " ms late" : " ms early");
}

// --- Transform (Randomize, Ramp, Humanize) ------------------------------------------------------------------------------

VaryContext PianoRollView::vary_context() const {
  const Project& p = app_.project();
  VaryContext ctx;
  ctx.tempo = p.tempo;
  ctx.beat = p.beat_ticks();
  ctx.bar = p.bar_ticks();
  const Clip* c = p.find_clip(rz_.clip);
  ctx.clip_length = c ? c->length : 0;
  if (rz_.p.target == VaryTarget::Lock) ctx.lock_default = p.track_param(app_.track(), rz_.p.lock);
  return ctx;
}

void PianoRollView::randomize_undo() {
  // Only if its change is still the last step (an undo by hand while the panel was open took it).
  if (rz_.applied && app_.history().revision() == rz_.revision) app_.history().undo();
  rz_.applied = false;
}

void PianoRollView::randomize_apply() {
  randomize_undo();
  int full = 0;
  const std::vector<Note> out = vary_notes(rz_.originals, rz_.p, vary_context(), &full);
  bool changed = false;
  for (size_t i = 0; i < out.size(); ++i) changed |= !(out[i] == rz_.originals[i]);
  if (changed) {
    EditHistory& h = app_.history();
    h.begin_group();
    for (size_t i = 0; i < out.size(); ++i)
      if (!(out[i] == rz_.originals[i])) h.change_note(rz_.clip, out[i]);
    h.end_group();
    rz_.applied = true;
    rz_.revision = h.revision();
  }
  if (full) app_.message("Up to 4 locks per note: " + std::to_string(full) + (full == 1 ? " note" : " notes") + " left as before", 3);
  app_.invalidate_all();
}

void PianoRollView::randomize_defaults() {
  VaryParams& p = rz_.p;
  switch (p.target) {
    case VaryTarget::Velocity: p.amount = 10; break;
    case VaryTarget::Probability: p.amount = 10; break;
    case VaryTarget::Timing: p.amount = 8; break;
    case VaryTarget::Lock: p.amount = 10; break;
    case VaryTarget::Pitch: p.amount = 2; break;
  }
  // Ramp: from the first note's value to the last's (in time); timing, from no change to none.
  const VaryContext ctx = vary_context();
  const Note* first = nullptr;
  const Note* last = nullptr;
  for (const Note& n : rz_.originals) {
    if (!first || n.start < first->start) first = &n;
    if (!last || n.start > last->start) last = &n;
  }
  p.from = first ? vary_value(*first, p, ctx) : 0;
  p.to = last ? vary_value(*last, p, ctx) : 0;
  if (p.target == VaryTarget::Pitch && first && last) {  // a chord's lowest note
    for (const Note& n : rz_.originals) {
      if (n.start == first->start) p.from = std::min(p.from, float(n.pitch));
      if (n.start == last->start) p.to = std::min(p.to, float(n.pitch));
    }
  }
}

void PianoRollView::open_randomize(uint32_t clip, std::vector<uint32_t> ids) {
  const Clip* c = app_.project().find_clip(clip);
  if (!c) return;
  rz_ = Randomize();
  rz_.clip = clip;
  for (uint32_t id : ids)
    if (const Note* n = c->find(id)) {
      rz_.ids.push_back(id);
      rz_.originals.push_back(*n);
      for (int i = 0; i < n->num_locks; ++i)
        if (std::find(rz_.locks.begin(), rz_.locks.end(), n->locks[i].id) == rz_.locks.end()) rz_.locks.push_back(n->locks[i].id);
    }
  if (rz_.originals.empty()) return;
  // Then every per-note setting of the track's sound, locked or not: a note without the lock gets one.
  for (ParamId pid : automatable_params(app_.project().tracks[size_t(app_.track())]))
    if (pid < 100 && std::find(rz_.locks.begin(), rz_.locks.end(), pid) == rz_.locks.end()) rz_.locks.push_back(pid);
  rz_.p.seed = uint32_t(app_.platform().micros()) | 1u;
  rz_.p.key = app_.project().key;
  rz_.p.scale = app_.project().scale;
  randomize_defaults();
  randomize_apply();
  randomize_panel(0);
}

void PianoRollView::randomize_panel(int row) {
  App& app = app_;
  VaryParams& p = rz_.p;
  const Track& track = app.project().tracks[size_t(app.track())];
  std::vector<InspectorField> fields;
  auto changed = [this] { randomize_apply(); };
  // Mode: the rows below are its own, so changing it builds the panel again.
  fields.push_back({"Mode",
                    [&p] {
                      static const char* const names[] = {"Random", "Ramp", "Humanize"};
                      return std::string(names[int(p.mode)]);
                    },
                    [this, &p](int step, bool) {
                      p.mode = VaryMode((int(p.mode) + step + 3) % 3);
                      if (p.mode == VaryMode::Humanize) p.target = VaryTarget::Velocity;
                      randomize_defaults();
                      randomize_apply();
                      randomize_panel(0);
                    }});
  if (p.mode != VaryMode::Humanize) {
    // Setting: velocity, probability, timing, pitch, the settings locked on the notes, then the
    // track's other per-note settings.
    static const VaryTarget kFixed[] = {VaryTarget::Velocity, VaryTarget::Probability, VaryTarget::Timing, VaryTarget::Pitch};
    static constexpr int n_fixed = 4;
    const int n_targets = n_fixed + int(rz_.locks.size());
    auto index = [this, &p] {
      if (p.target != VaryTarget::Lock) return int(std::find(kFixed, kFixed + n_fixed, p.target) - kFixed);
      const auto it = std::find(rz_.locks.begin(), rz_.locks.end(), p.lock);
      return n_fixed + int(it - rz_.locks.begin());
    };
    fields.push_back({"Setting",
                      [&p, &track] {
                        switch (p.target) {
                          case VaryTarget::Velocity: return std::string("Velocity");
                          case VaryTarget::Probability: return std::string("Probability");
                          case VaryTarget::Timing: return std::string("Timing");
                          case VaryTarget::Pitch: return std::string("Pitch");
                          case VaryTarget::Lock: return param_name(track, p.lock);
                        }
                        return std::string();
                      },
                      [this, &p, index, n_targets](int step, bool) {
                        const int i = (index() + step + n_targets) % n_targets;
                        if (i < n_fixed) p.target = kFixed[i];
                        else p.target = VaryTarget::Lock, p.lock = rz_.locks[size_t(i - n_fixed)];
                        randomize_defaults();
                        randomize_apply();
                        // Pitch has rows of its own (the key and scale), and the explanations change.
                        randomize_panel(app_.inspector_selection());
                      }});
    if (p.target == VaryTarget::Pitch) {
      fields.push_back({"Scale", [&p] { return std::string(scale_name(p.scale)); },
                        [this, &p, changed](int step, bool) {
                          const int n = int(ScaleType::kCount);
                          const bool was_chromatic = p.scale == ScaleType::Chromatic;
                          p.scale = ScaleType((int(p.scale) + step + n) % n);
                          changed();
                          // Key only matters for a scale.
                          if (was_chromatic != (p.scale == ScaleType::Chromatic)) randomize_panel(app_.inspector_selection());
                        }});
      if (p.scale != ScaleType::Chromatic)
        fields.push_back({"Key", [&p] { return std::string(key_name(p.key)); },
                          [&p, changed](int step, bool) {
                            p.key = (p.key + step + 12) % 12;
                            changed();
                          }});
    }
  }
  auto ms = [](float v) {
    char b[24];
    std::snprintf(b, sizeof b, "%+.0f ms", double(v));
    return std::string(std::fabs(v) < 0.5f ? "0 ms" : b);
  };
  if (p.mode == VaryMode::Random) {
    fields.push_back({"Amount",
                      [&p] {
                        const int a = int(std::lround(p.amount));
                        switch (p.target) {
                          case VaryTarget::Velocity: return "+/-" + std::to_string(a);
                          case VaryTarget::Timing: return "+/-" + std::to_string(a) + " ms";
                          case VaryTarget::Pitch: return "+/-" + std::to_string(a) + (a == 1 ? " note" : " notes");
                          default: return "+/-" + std::to_string(a) + "%";
                        }
                      },
                      [&p, changed](int step, bool coarse) {
                        const float most = p.target == VaryTarget::Velocity ? 64 : p.target == VaryTarget::Pitch ? 24 : 50;
                        p.amount = std::max(1.0f, std::min(most, p.amount + float(step * (coarse ? 10 : 1))));
                        changed();
                      }});
  } else if (p.mode == VaryMode::Ramp) {
    auto show = [&p, &track, ms](float v) {
      switch (p.target) {
        case VaryTarget::Velocity: return std::to_string(int(std::lround(v)));
        case VaryTarget::Probability: return std::to_string(int(std::lround(v))) + "%";
        case VaryTarget::Timing: return ms(v);
        case VaryTarget::Pitch: return note_name(int(std::lround(v)));
        case VaryTarget::Lock: return format_track_param(track, p.lock, v);
      }
      return std::string();
    };
    auto step_value = [&p, &track](float v, int step, bool coarse) {
      switch (p.target) {
        case VaryTarget::Velocity: return std::max(1.0f, std::min(127.0f, v + float(step * (coarse ? 10 : 1))));
        case VaryTarget::Probability: return std::max(0.0f, std::min(100.0f, v + float(step * (coarse ? 10 : 1))));
        case VaryTarget::Timing: return std::max(-50.0f, std::min(50.0f, v + float(step * (coarse ? 10 : 1))));
        case VaryTarget::Lock: return step_track_param(track, p.lock, v, step, coarse, 0.01f);
        case VaryTarget::Pitch: {  // a note of the scale, or an octave
          const int to = coarse ? int(std::lround(v)) + 12 * step : scale_step(int(std::lround(v)), step, p.key, p.scale);
          return to >= 0 && to < 128 ? float(to) : v;
        }
      }
      return v;
    };
    fields.push_back({"From", [&p, show] { return show(p.from); },
                      [&p, step_value, changed](int step, bool coarse) {
                        p.from = step_value(p.from, step, coarse);
                        changed();
                      }});
    fields.push_back({"To", [&p, show] { return show(p.to); },
                      [&p, step_value, changed](int step, bool coarse) {
                        p.to = step_value(p.to, step, coarse);
                        changed();
                      }});
  } else {
    fields.push_back({"Timing", [&p] { return "+/-" + std::to_string(int(std::lround(p.drift_ms))) + " ms"; },
                      [&p, changed](int step, bool coarse) {
                        p.drift_ms = std::max(1.0f, std::min(50.0f, p.drift_ms + float(step * (coarse ? 10 : 1))));
                        changed();
                      }});
    fields.push_back({"Lands on",
                      [&p] {
                        static const char* const names[] = {"Each bar", "Each beat", "Anywhere"};
                        return std::string(names[int(p.anchor)]);
                      },
                      [&p, changed](int step, bool) {
                        p.anchor = VaryAnchor((int(p.anchor) + step + 3) % 3);
                        changed();
                      }});
    fields.push_back({"Velocity",
                      [&p] {
                        const int a = int(std::lround(p.velocity_amount));
                        return a ? "+/-" + std::to_string(a) : std::string("Off");
                      },
                      [&p, changed](int step, bool coarse) {
                        p.velocity_amount = std::max(0.0f, std::min(32.0f, p.velocity_amount + float(step * (coarse ? 10 : 1))));
                        changed();
                      }});
  }
  // What each row does, for the mode and setting chosen: shown along the panel's bottom.
  const bool timing = p.target == VaryTarget::Timing, pitch = p.target == VaryTarget::Pitch,
             lock = p.target == VaryTarget::Lock;
  for (InspectorField& f : fields) {
    const std::string& l = f.label;
    if (l == "Mode")
      f.help = p.mode == VaryMode::Random ? "Random: each note's setting moves up or down by a random amount. Y rolls again."
               : p.mode == VaryMode::Ramp ? "Ramp: the setting changes steadily from the first note to the last, by where they fall in time."
                                          : "Humanize: the timing drifts a little early or late, as a player's does. Y rolls again.";
    else if (l == "Setting")
      f.help = p.target == VaryTarget::Velocity      ? "What to change: how hard each note is played."
               : p.target == VaryTarget::Probability ? "What to change: how likely each note is to play."
               : timing ? "What to change: when each note starts. Lengths stay the same."
               : pitch  ? "What to change: each note's pitch. Notes stay on the scale, and chords move together."
                        : "What to change: a sound setting, per note. Notes that don't have it locked get a lock.";
    else if (l == "Scale")
      f.help = "Notes land only on this scale's notes. It starts on the song's scale; Chromatic allows any note.";
    else if (l == "Key")
      f.help = "The scale's key. It starts on the song's key.";
    else if (l == "Amount")
      f.help = timing  ? "The most each note can move earlier or later."
               : pitch ? "The most each note can move up or down, counted in notes of the scale."
               : lock  ? "The most each note's setting can move up or down, as a share of its whole range."
                       : "The most each note can move up or down from where it is now.";
    else if (l == "From")
      f.help = timing  ? "How far the first note moves: minus is earlier. The notes between move steadily towards To."
               : pitch ? "The first note's pitch (a chord's lowest note). R + Left / Right moves by octaves."
                       : "The first note's value. The notes between change steadily towards To.";
    else if (l == "To")
      f.help = timing  ? "How far the last note moves: minus is earlier."
               : pitch ? "The last note's pitch (a chord's lowest note). R + Left / Right moves by octaves."
                       : "The last note's value.";
    else if (l == "Timing")
      f.help = "The most the timing drifts, early or late. Notes near each other drift together.";
    else if (l == "Lands on")
      f.help = "Where the playing is exactly in time again: on each bar line, on each beat, or nowhere in particular.";
    else if (l == "Velocity")
      f.help = "How much each note's velocity varies. Off leaves it alone.";
  }
  const size_t n = rz_.originals.size();
  app.open_inspector(n == 1 ? "Transform 1 note" : "Transform " + std::to_string(n) + " notes", std::move(fields));
  App::InspectorTrial trial;
  trial.keep = [this, &app] {
    const bool kept = rz_.applied;
    rz_ = Randomize();
    if (kept) app.message("Kept: Select + B undoes it");
  };
  trial.cancel = [this] {
    randomize_undo();
    rz_ = Randomize();
    app_.invalidate_all();
  };
  if (p.mode != VaryMode::Ramp)
    trial.reroll = [this] {
      rz_.p.seed = rz_.p.seed * 1664525u + 1013904223u;
      randomize_apply();
    };
  app.set_inspector_trial(std::move(trial));
  app.select_inspector_row(row);
}

void PianoRollView::open_clip_settings() {
  App& app = app_;
  Clip* clip = app.open_clip();
  if (!clip) return;
  const uint32_t cid = clip->id;
  std::vector<InspectorField> fields;
  // Placed more than once (linked: editing it changes them all), said first, as it's easily
  // forgotten by now; A gives this one a clip of its own (App::unlink_clip).
  if (const Placement* pl = app.open_placement(); pl && app.project().placements_of(pl->clip_id) > 1)
    fields.push_back({App::linked_label(app.project().placements_of(pl->clip_id)),
                      [] { return std::string("A: unlink this one"); }, nullptr, [&app] {
                        const Placement* p = app.open_placement();
                        app.close_inspector();
                        if (p) app.unlink_clip(app.track(), p->start);
                      }});
  // The clip's loop (what a placement in the arrangement repeats), then the grid and the rest.
  fields.push_back({"Loop length", [&app, cid] {
                      const Clip* c = app.project().find_clip(cid);
                      char b[24];
                      std::snprintf(b, sizeof b, "%.2f bars", c ? double(c->length) / app.project().bar_ticks() : 0.0);
                      return std::string(b);
                    },
                    [&app, cid](int step, bool coarse) {
                      const Clip* c = app.project().find_clip(cid);
                      if (!c) return;
                      Clip copy = *c;
                      const Tick unit = coarse ? app.project().bar_ticks() : app.project().beat_ticks();
                      copy.length = std::max(unit, (copy.length + step * unit) / unit * unit);
                      app.history().change_clip(copy);
                    }});
  // The loop made as long as the arrangement plays this clip where it was opened from: after
  // shrinking a clip there, or to stop one repeating.
  if (app.open_placement())
    fields.push_back({"Fit loop",
                      [&app, cid] {
                        const Placement* pl = app.open_placement();
                        const Clip* c = app.project().find_clip(cid);
                        if (!pl || !c) return std::string("-");
                        const Tick fit = pl->offset + pl->length;
                        if (c->length == fit) return std::string("fits");
                        char b[32];
                        const Tick bar = app.project().bar_ticks();
                        std::snprintf(b, sizeof b, "to %g bar%s", double(fit) / bar, fit == bar ? "" : "s");
                        return std::string(b);
                      },
                      nullptr,
                      [&app, cid] {
                        const Placement* pl = app.open_placement();
                        const Clip* c = app.project().find_clip(cid);
                        if (!pl || !c || c->length == pl->offset + pl->length) return;
                        Clip copy = *c;
                        copy.length = pl->offset + pl->length;
                        app.history().change_clip(copy);
                      }});
  fields.push_back({"Grid", [this] { return std::string(kSnaps[snap_index_].name); },
                    [this](int step, bool) {
                      snap_index_ = std::max(0, std::min(kNumSnaps - 1, snap_index_ + step));
                      cursor_ = cursor_ / snap() * snap();
                      keep_cursor_visible(layout());
                    }});
  fields.push_back({"Key", [&app] { return std::string(key_name(app.project().key)); },
                    [&app](int step, bool) { app.history().set_key_scale(app.project().key + step + 12, app.project().scale); }});
  fields.push_back({"Scale", [&app] { return std::string(scale_name(app.project().scale)); },
                    [&app](int step, bool) {
                      int n = int(ScaleType::kCount);
                      app.history().set_key_scale(app.project().key, ScaleType((int(app.project().scale) + step + n) % n));
                    }});
  fields.push_back({"Fold to scale", [this] { return std::string(fold_ ? "On" : "Off"); },
                    [this](int, bool) {
                      fold_ = !fold_;
                      rebuild_rows();
                      keep_cursor_visible(layout());
                    }});
  fields.push_back({"Automation lane", [this] { return lane_ < 0 ? std::string("Off") : lane_name(); },
                    [this](int step, bool) {
                      const std::vector<int> options = lane_options(true);
                      auto it = std::find(options.begin(), options.end(), lane_);
                      int idx = it == options.end() ? 1 : int(it - options.begin());
                      lane_ = options[size_t((idx + step + int(options.size())) % int(options.size()))];
                      if (lane_ < 0) lane_focus_ = false;
                    }});
  if (!app.note_clipboard().empty())
    fields.push_back({"Paste at cursor", [&app] {
                        const size_t n = app.note_clipboard().size();
                        return std::to_string(n) + (n == 1 ? " note: press A" : " notes: press A");
                      },
                      nullptr, [this, &app] {
                        app.close_inspector();
                        paste();
                      }});
  fields.push_back({"Select all", [] { return std::string("press A (or Y + A)"); }, nullptr, [this, &app] {
                      app.close_inspector();
                      select_all();
                    }});
  fields.push_back({"Replace with MIDI file", [] { return std::string("press A"); }, nullptr,
                    [&app, cid] { app.arrangement().open_replace_from_midi(app.track(), cid); }});
  fields.back().opens = true;
  fields.push_back({"Export MIDI file", [] { return std::string("press A"); }, nullptr,
                    [&app, cid] { app.arrangement().export_clip_midi(app.track(), cid); }});
  fields.push_back({"Snap all notes to grid", [] { return std::string("press A"); }, nullptr,
                    [this, &app, cid] {
                      const Clip* c = app.project().find_clip(cid);
                      if (!c) return;
                      Clip copy = *c;
                      for (Note& n : copy.notes) snap_note(n, snap(), copy.length);
                      copy.sort();
                      app.history().change_clip(copy);
                      app.message("Snapped to the grid");
                    }});
  // The way up to the main menu (Menu and Select + X here open this panel).
  fields.push_back({"Main menu", [] { return std::string("press A"); }, nullptr, [&app] { app.open_main_menu(); }});
  fields.back().opens = true;
  app.open_inspector("Clip", std::move(fields));
}

void PianoRollView::handle_input() {
  const InputTracker& in = app_.input();
  EditHistory& h = app_.history();
  Clip* clip = app_.open_clip();
  const int track = app_.track();
  const Layout l = layout();
  rebuild_rows();

  // A new clip (or a different one) resets the cursor and selection.
  if (clip && clip->id != shown_clip_) {
    shown_clip_ = clip->id;
    selection_.clear();
    cursor_ = scroll_ = 0;
    if (!clip->notes.empty()) cursor_pitch_ = clip->notes.front().pitch;
    top_row_ = std::max(0, row_of(cursor_pitch_) - 10);
    keep_cursor_visible(l);
  }

  // L/R held with the d-pad: the grid and paging.
  // The lane strip has its own d-pad meanings; there R means bigger steps.
  if (lane_focus_ && lane_ >= 0 && clip) {
    if (in.pressed(kX)) {
      open_settings();
      return;
    }
    // L or R + Left/Right: the grid, as on the notes (R + Up/Down stay bigger steps).
    if ((in.held(kL) || in.held(kR)) && (in.pressed_or_repeat(kLeft) || in.pressed_or_repeat(kRight))) {
      const int was = snap_index_;
      if (in.pressed_or_repeat(kLeft)) snap_index_ = std::max(0, snap_index_ - 1);
      else snap_index_ = std::min(kNumSnaps - 1, snap_index_ + 1);
      if (snap_index_ != was) app_.message(std::string("Grid: ") + kSnaps[snap_index_].name);
      if (cursor_ < clip->length) cursor_ = cursor_ / snap() * snap();
      keep_cursor_visible(layout());
      app_.invalidate(app_.content_rect());
      return;
    }
    // Y + Left/Right: the previous or next setting, without the Clip panel.
    if (in.held(kY)) {
      const int dir = in.pressed_or_repeat(kRight) ? 1 : in.pressed_or_repeat(kLeft) ? -1 : 0;
      if (dir) {
        end_take();
        const std::vector<int> options = lane_options(false);
        auto it = std::find(options.begin(), options.end(), lane_);
        const int idx = it == options.end() ? 0 : int(it - options.begin());
        lane_ = options[size_t((idx + dir + int(options.size())) % int(options.size()))];
        if (lane_ == 0) clamp_cursor();  // velocity has no end line
        app_.message("Automation lane: " + lane_name());
        app_.invalidate(app_.content_rect());
      }
      return;
    }
    lane_input(motion_record());
    return;
  }
  end_take();
  const bool lr = in.held(kL) || in.held(kR);
  if (lr && !in.held(kA) && !in.held(kB) && !in.held(kY)) {
    bool used = false;
    const int snap_was = snap_index_;
    if (in.pressed_or_repeat(kLeft)) snap_index_ = std::max(0, snap_index_ - 1), used = true;
    if (in.pressed_or_repeat(kRight)) snap_index_ = std::min(kNumSnaps - 1, snap_index_ + 1), used = true;
    if (snap_index_ != snap_was) app_.message(std::string("Grid: ") + kSnaps[snap_index_].name);
    const int page = std::max(1, l.grid.h / l.row_h - 2);
    if (in.pressed_or_repeat(kUp)) cursor_pitch_ = shifted_pitch(cursor_pitch_, page, false), used = true;
    if (in.pressed_or_repeat(kDown)) cursor_pitch_ = shifted_pitch(cursor_pitch_, -page, false), used = true;
    if (used) {
      cursor_ = cursor_ / snap() * snap();
      keep_cursor_visible(l);
      app_.invalidate(app_.content_rect());
    }
    return;
  }
  if (!clip) {
    // Nothing to edit yet: A makes a one-bar clip after the track's last one.
    if (in.pressed(kA)) {
      Tick at = 0;
      for (const Placement& pl : app_.project().tracks[size_t(track)].arrangement) at = std::max(at, pl.start + pl.length);
      h.add_clip(track, app_.project().bar_ticks(), app_.project().round_up_to_bar(at));
      app_.message("New clip");
    }
    return;
  }
  const uint32_t cid = clip->id;
  const Tick s = snap();
  // L held with A or B: fine steps, an eighth of the grid, for notes off the grid.
  const bool fine = in.held(kL) && (in.held(kA) || in.held(kB));
  const Tick f = std::max<Tick>(1, s / 8);
  bool moved = false;

  // Analog sticks, where there are any: up / down change the velocity (the left stick by 8, the
  // right by 1), left / right move the notes in time (the left stick by the grid, the right by about
  // 2 ms). For the selection, or the note under the cursor, as A and B are, or the notes the last
  // push moved if nothing has changed since; a push and everything until the sticks are let go is
  // one undo step.
  {
    const double tick_ms = 60000.0 / (double(app_.project().tempo) * double(kTicksPerQuarter));
    const Tick micro = std::max<Tick>(1, Tick(std::lround(2.0 / tick_ms)));
    const int dv = in.stick_step(1) * 8 + in.stick_step(3);
    const Tick dt = Tick(in.stick_step(0)) * s + Tick(in.stick_step(2)) * micro;
    if (dv || dt) {
      if (!nudging_) {
        nudging_ = true;
        const bool same = nudge_kept_ && nudge_clip_ == cid && nudge_cursor_ == cursor_ &&
                          nudge_cursor_pitch_ == cursor_pitch_ && nudge_sel_ == selection_;
        if (same) {
          std::vector<uint32_t> ids;
          for (uint32_t id : nudge_ids_)
            if (clip->find(id)) ids.push_back(id);
          nudge_ids_ = std::move(ids);
        }
        if (!same || nudge_ids_.empty()) {
          nudge_ids_ = targets();
          const Note* under = note_under_cursor();
          nudge_follow_ = nudge_ids_.size() == 1 && under && under->id == nudge_ids_[0];
        }
        h.begin_gesture();
      }
      std::string msg;
      Tick moved_by = 0;
      for (uint32_t id : nudge_ids_) {
        const Note* cur = clip->find(id);
        if (!cur) continue;
        Note n = *cur;
        if (dv) n.velocity = uint8_t(std::max(1, std::min(127, int(n.velocity) + dv)));
        if (dt) {
          const Tick to = std::max<Tick>(0, std::min(clip->length - n.length, n.start + dt));
          if (msg.empty()) moved_by = to - n.start;
          n.start = to;
        }
        if (msg.empty()) msg = dv ? "Velocity " + std::to_string(n.velocity) : nudge_text(n.start);
        h.change_note(cid, n);
        clip = app_.open_clip();
      }
      // The cursor keeps up with a note it's on when it moves by whole steps.
      if (nudge_follow_ && moved_by && moved_by % s == 0) cursor_ = std::max<Tick>(0, cursor_ + moved_by);
      nudge_kept_ = !nudge_ids_.empty();
      nudge_clip_ = cid;
      nudge_cursor_ = cursor_;
      nudge_cursor_pitch_ = cursor_pitch_;
      nudge_sel_ = selection_;
      if (msg.empty()) msg = "Select notes, or put the cursor on one";
      app_.message(msg);
      moved = true;
    }
    if (!in.stick_held()) nudging_ = false;
  }

  // A: add or select; held: resize (left/right) or transpose (up/down). With Y held: select every
  // note in the clip.
  if (in.held(kY) && in.pressed(kA)) {
    y_selected_all_ = true;  // releasing Y mustn't toggle a note or select an area
    a_used_ = true;
    h.begin_gesture();  // the release of A ends it
    select_all();
    moved = true;
  } else if (in.pressed(kA)) {
    a_used_ = false;
    h.begin_gesture();
    if (const Note* existing = note_under_cursor()) {
      if (!contains(selection_, existing->id)) selection_ = {existing->id};
      last_length_ = existing->length;
      audition(existing->pitch);
    } else {
      Note n;
      n.start = cursor_;
      n.length = std::max<Tick>(1, std::min(last_length_, clip->length - cursor_));
      n.pitch = uint8_t(cursor_pitch_);
      uint32_t id = h.add_note(cid, n);
      selection_ = {id};
      audition(cursor_pitch_);
    }
    moved = true;
  }
  if (in.held(kA) && !in.pressed(kA)) {
    const int dt = in.pressed_or_repeat(kRight) ? 1 : in.pressed_or_repeat(kLeft) ? -1 : 0;
    const int dp = in.pressed_or_repeat(kUp) ? 1 : in.pressed_or_repeat(kDown) ? -1 : 0;
    if (dt || dp) {
      std::vector<uint32_t> ids = targets();
      const bool octave = in.held(kR);
      for (uint32_t id : ids) {
        Note n = *clip->find(id);
        if (dt && fine) {
          n.length = std::max(f, std::min(n.length + dt * f, clip->length - n.start));
          last_length_ = n.length;
        } else if (dt) {
          Tick len = n.length + dt * s;
          if (len < s) len = dt < 0 ? std::min(n.length, s) : s;
          n.length = std::min(len, clip->length - n.start);
          last_length_ = n.length;
        }
        if (dp) n.pitch = uint8_t(shifted_pitch(n.pitch, dp, octave));
        h.change_note(cid, n);
        clip = app_.open_clip();
      }
      if (dp) {
        cursor_pitch_ = shifted_pitch(cursor_pitch_, dp, octave);
        audition(cursor_pitch_);
      }
      a_used_ = moved = true;
    }
  }
  if (in.released(kA)) h.end_gesture();

  // B: delete; held: move.
  if (in.pressed(kB)) {
    b_used_ = false;
    h.begin_gesture();
  }
  if (in.held(kB) && !in.pressed(kB)) {
    const int dt = in.pressed_or_repeat(kRight) ? 1 : in.pressed_or_repeat(kLeft) ? -1 : 0;
    const int dp = in.pressed_or_repeat(kUp) ? 1 : in.pressed_or_repeat(kDown) ? -1 : 0;
    if (dt || dp) {
      std::vector<uint32_t> ids = targets();
      selection_ = ids;
      const bool octave = in.held(kR);
      // Move in time only if every note stays inside the clip. Fine moves leave the cursor where it
      // is, on the grid.
      const Tick by = dt * (fine ? f : s);
      bool time_ok = dt != 0;
      for (uint32_t id : ids) {
        const Note& n = *clip->find(id);
        if (n.start + by < 0 || n.start + n.length + by > clip->length) time_ok = false;
      }
      for (uint32_t id : ids) {
        Note n = *clip->find(id);
        if (time_ok) n.start += by;
        if (dp) n.pitch = uint8_t(shifted_pitch(n.pitch, dp, octave));
        h.change_note(cid, n);
        clip = app_.open_clip();
      }
      if (time_ok && !fine) cursor_ = std::max<Tick>(0, cursor_ + by);
      if (dp) cursor_pitch_ = shifted_pitch(cursor_pitch_, dp, octave);
      if (!ids.empty()) audition(cursor_pitch_);
      b_used_ = moved = true;
    }
  }
  if (in.released(kB)) {
    if (!b_used_) {
      std::vector<uint32_t> ids = targets();
      for (uint32_t id : ids) {
        h.remove_note(cid, id);
        selection_.erase(std::remove(selection_.begin(), selection_.end(), id), selection_.end());
      }
      if (ids.size() > 1) app_.message("Deleted " + std::to_string(ids.size()) + " notes");
      moved = true;
    }
    h.end_gesture();
  }

  // Y: rectangle selection while held; alone, toggle the note under the cursor.
  if (in.pressed(kY)) {
    y_used_ = false;
    y_selected_all_ = false;
    y_anchor_tick_ = cursor_;
    y_anchor_pitch_ = cursor_pitch_;
  }

  // X: settings for the selection, or the clip.
  if (in.pressed(kX)) {
    open_settings();
    return;
  }

  // Plain d-pad (also while Y is held, to stretch the selection).
  if (!in.held(kA) && !in.held(kB)) {
    const Tick last = std::max<Tick>(0, (clip->length - 1) / s * s);
    if (in.pressed_or_repeat(kLeft)) cursor_ = std::max<Tick>(0, cursor_ - s), moved = true;
    if (in.pressed_or_repeat(kRight)) cursor_ = std::min(last, cursor_ + s), moved = true;
    if (in.pressed_or_repeat(kUp)) cursor_pitch_ = shifted_pitch(cursor_pitch_, 1, false), moved = true;
    if (in.pressed_or_repeat(kDown)) cursor_pitch_ = shifted_pitch(cursor_pitch_, -1, false), moved = true;
    if (moved && in.held(kY)) y_used_ = true;
  }

  if (in.released(kY) && y_selected_all_) {
    y_selected_all_ = false;
  } else if (in.released(kY)) {
    if (y_used_) {
      const Tick t0 = std::min(y_anchor_tick_, cursor_), t1 = std::max(y_anchor_tick_, cursor_) + s;
      const int p0 = std::min(y_anchor_pitch_, cursor_pitch_), p1 = std::max(y_anchor_pitch_, cursor_pitch_);
      selection_.clear();
      for (const Note& n : clip->notes)
        if (n.pitch >= p0 && n.pitch <= p1 && n.start < t1 && n.start + n.length > t0) selection_.push_back(n.id);
      app_.message(std::to_string(selection_.size()) + " selected");
    } else if (const Note* n = note_under_cursor()) {
      if (contains(selection_, n->id)) selection_.erase(std::find(selection_.begin(), selection_.end(), n->id));
      else selection_.push_back(n->id);
    } else {
      selection_.clear();
    }
    moved = true;
  }

  if (moved || in.pressed(~0u) || in.released(~0u)) {
    rebuild_rows();
    keep_cursor_visible(l);
    app_.invalidate(app_.content_rect());
  }
}

void PianoRollView::tick() {
  // A take ends when playing stops, or a panel opens over the roll.
  if (take_.on) {
    Tick ct;
    if (!lane_focus_ || app_.inspector_open() || !play_tick(ct)) end_take();
  }
  const Layout l = layout();
  int x = -1;
  const Placement* pl = app_.open_placement();
  const Clip* clip = app_.open_clip();
  if (app_.engine().playing() && pl && clip && clip->length > 0) {
    const Tick pos = app_.engine().position();
    if (pos >= pl->start && pos < pl->start + pl->length) {
      const Tick ct = (pos - pl->start + pl->offset) % clip->length;
      x = tick_x(l, ct);
      if (x < l.grid.x || x >= l.grid.right()) x = -1;
    }
  }
  if (x != last_playhead_x_) {
    const int w = int(app_.u(6)) + 2;  // the line, and the marker in the ruler (5 points each side)
    if (last_playhead_x_ >= 0) app_.invalidate(Rect{last_playhead_x_ - w, l.ruler.y, 2 * w + 1, l.ruler.h + l.grid.h + l.lane.h});
    if (x >= 0) app_.invalidate(Rect{x - w, l.ruler.y, 2 * w + 1, l.ruler.h + l.grid.h + l.lane.h});
    last_playhead_x_ = x;
  }
}

std::vector<Hint> PianoRollView::hints() const {
  const InputTracker& in = app_.input();
  if (lane_focus_ && lane_ > 0 && app_.engine().playing())
    return {{"Hold right stick", "record"}, {"Up/Down", "value"}, {"B", "remove"}, {"Y+Left/Right", "lane"}};
  if (lane_focus_ && lane_ > 0)
    return {{"A", "add point"}, {"Up/Down", "value"}, {"B", "remove"}, {"Y+Left/Right", "lane"}, {"Select+Up", "notes"}};
  if (lane_focus_ && lane_ == 0)
    return {{"Left/Right", "move"}, {"Up/Down", "velocity"}, {"B", "reset"}, {"Y+Left/Right", "lane"}, {"Select+Up", "notes"}};
  if (in.held(kA)) return {{"Left/Right", "length"}, {"L+Left/Right", "fine"}, {"Up/Down", "pitch"}, {"R+Up/Down", "octave"}};
  if (in.held(kB)) return {{"D-pad", "move"}, {"L+Left/Right", "fine"}, {"R+Up/Down", "octave"}, {"release", "delete"}};
  if (in.held(kY)) return {{"D-pad", "select area"}, {"A", "select all"}, {"release", "toggle note"}};
  if (in.held(kL) || in.held(kR)) return {{"Left/Right", "grid"}, {"Up/Down", "page"}, {"Start", "from cursor"}};
  if (!app_.open_clip()) return {{"A", "new clip"}, {"L2", "arrange"}};
  return {{"A", "add"}, {"B", "delete"}, {"Y", "select"}, {"X", "note/clip"}, {"Start", "play"}};
}

void PianoRollView::draw(Canvas& c) {
  const Theme& th = app_.theme();
  const Project& p = app_.project();
  const Layout l = layout();
  const Rect content = app_.content_rect();
  const Clip* clip = app_.open_clip();
  const Placement* open_pl = app_.open_placement();
  const Font& small = Font::get(FontFace::CondensedBold, app_.u(14));
  const Font& label = Font::get(FontFace::CondensedSemiBold, app_.u(12));
  const Color col = app_.track_colour(app_.track());
  const int colour_index = int(p.tracks[size_t(app_.track())].colour);
  const Color deep = th.track_ink(colour_index);
  const int line = std::max(1, int(app_.u(1)));
  rebuild_rows();

  if (!clip) {
    c.fill(content, th.background);
    const Font& f = Font::get(FontFace::Regular, app_.u(14));
    const char* msg = "No clip on this track. Press A to make one.";
    c.text(f, content.x + (content.w - f.measure(msg)) / 2, content.y + content.h / 2, msg, th.text_secondary);
    return;
  }
  const Tick s = snap();
  const int visible_rows = (l.grid.h + l.row_h - 1) / l.row_h;

  // Ruler: bar numbers and beat ticks; the corner above the keys shows the grid.
  c.fill(Rect{content.x, content.y, l.keys.w, l.ruler.h}, th.panel);
  c.fill(l.ruler, th.header);
  const int rbase = small.baseline_in(l.ruler.y, l.ruler.h);
  c.text(small, content.x + app_.u(8), rbase, kSnaps[snap_index_].name, th.text_secondary);
  const Tick right_tick = scroll_ + Tick(int64_t(l.grid.w) * s / l.cell_w) + s;
  const Tick bar = p.bar_ticks(), beat = p.beat_ticks();
  for (Tick t = scroll_ / beat * beat; t < right_tick; t += beat) {
    int x = tick_x(l, t);
    if (x < l.ruler.x) continue;
    if (t % bar == 0) {
      c.vline(x, l.ruler.y + int(app_.u(6)), l.ruler.bottom(), th.grid_bar);
      c.text(small, x + app_.u(4), rbase, std::to_string(t / bar + 1).c_str(), th.text);
    } else if (int64_t(beat) * l.cell_w / s >= int(app_.u(10))) {
      c.vline(x, l.ruler.bottom() - int(app_.u(4)), l.ruler.bottom(), th.grid_beat);
    }
  }
  // Linked (placed more than once): said at the ruler's right end, as editing changes them all.
  if (const Placement* opl = app_.open_placement()) {
    if (const int uses = p.placements_of(opl->clip_id); uses > 1) {
      char b[24];
      std::snprintf(b, sizeof b, "LINKED x%d", uses);
      const int pad = int(app_.u(8));
      const int w = int(small.measure(b)) + 2 * pad;
      const Rect tag{l.ruler.right() - w, l.ruler.y, w, l.ruler.h - line};
      c.fill(tag, th.header);
      c.vline(tag.x, l.ruler.y, l.ruler.bottom(), th.grid_bar);
      c.text(small, tag.x + pad, rbase, b, app_.track_colour(app_.track()));
    }
  }
  c.fill(Rect{content.x, l.ruler.bottom() - line, content.w, line}, th.text);

  // Lanes.
  for (int r = 0; r < visible_rows; ++r) {
    const int ri = top_row_ + r;
    const int y = l.grid.y + r * l.row_h;
    Rect lane{l.grid.x, y, l.grid.w, std::min(l.row_h, l.grid.bottom() - y)};
    if (ri >= int(rows_.size())) {
      c.fill(Rect{content.x, y, content.w, l.grid.bottom() - y}, th.background);
      break;
    }
    const int pitch = rows_[size_t(ri)];
    const bool scale_on = p.scale != ScaleType::Chromatic && !kit_track(p.tracks[size_t(app_.track())]);
    const bool kit = kit_track(p.tracks[size_t(app_.track())]);
    const bool shaded = kit ? false : scale_on ? !in_scale(pitch, p.key, p.scale) : is_black_key(pitch);
    c.fill(lane, shaded ? th.row_black : th.row_white);
    if (scale_on && ((pitch - p.key) % 12 + 12) % 12 == 0) c.fill(lane, th.scale_root);
    if (kit)  // named rows: a firmer line between them
      c.fill(Rect{lane.x, y + l.row_h - line, lane.w, line}, th.grid_beat);
    else
      c.hline(lane.x, lane.right(), y + l.row_h - 1, th.grid_step);
  }

  // Grid lines: steps (if not too dense), beats, bars.
  if (l.cell_w >= int(app_.u(6)))
    for (Tick t = scroll_ / s * s; t < right_tick; t += s) c.vline(tick_x(l, t), l.grid.y, l.grid.bottom(), th.grid_step);
  for (Tick t = scroll_ / beat * beat; t < right_tick; t += beat) {
    int x = tick_x(l, t);
    if (x >= l.grid.x) c.vline(x, l.grid.y, l.grid.bottom(), t % bar == 0 ? th.grid_bar : th.grid_beat);
  }
  // Past the end of the clip.
  const int end_x = tick_x(l, clip->length);
  if (end_x < l.grid.right()) {
    c.fill(Rect{std::max(end_x, l.grid.x), l.grid.y, l.grid.right() - std::max(end_x, l.grid.x), l.grid.h}, th.clip_end_shade);
    if (end_x >= l.grid.x) c.vline(end_x, l.ruler.y, l.grid.bottom(), th.text_secondary);
  }

  auto note_rect = [&](Tick start, Tick len, int pitch) -> Rect {
    const int r = row_of(pitch) - top_row_;
    if (r < 0 || r >= visible_rows) return Rect{};
    const int x0 = tick_x(l, start), x1 = tick_x(l, start + len);
    const int gap = std::max(1, int(app_.u(1)));
    return Rect{x0 + 1, l.grid.y + r * l.row_h + gap, std::max(2, x1 - x0 - 1), l.row_h - 2 * gap};
  };

  // Ghost notes: other tracks playing at the same time, faintly. (Not on kits: their rows are
  // sounds, not pitches.)
  if (open_pl && !kit_track(p.tracks[size_t(app_.track())])) {
    const Tick song0 = open_pl->start - open_pl->offset;  // song time of clip time 0
    for (int t = 0; t < int(p.tracks.size()); ++t) {
      if (t == app_.track()) continue;
      const Color gc = app_.track_colour(t).with_alpha(110);
      for (const Placement& op : p.tracks[size_t(t)].arrangement) {
        const Clip* oc = p.find_clip(op.clip_id);
        if (!oc || oc->length <= 0) continue;
        for (Tick rep = -op.offset; rep < op.length; rep += oc->length)
          for (const Note& n : oc->notes) {
            const Tick at = rep + n.start;
            if (at < 0 || at >= op.length) continue;
            const Tick ct = op.start + at - song0;
            if (ct + n.length < scroll_ || ct > right_tick || ct >= clip->length) continue;
            Rect r = note_rect(ct, n.length, n.pitch);
            if (!r.empty()) c.stroke_rect(r, 1, gc);
          }
      }
    }
  }

  // Selection rectangle while Y is held.
  if ((app_.input().held(kY) && y_used_) || area_) {
    const Tick t0 = std::min(y_anchor_tick_, cursor_), t1 = std::max(y_anchor_tick_, cursor_) + s;
    const int r0 = std::min(row_of(y_anchor_pitch_), row_of(cursor_pitch_)) - top_row_;
    const int r1 = std::max(row_of(y_anchor_pitch_), row_of(cursor_pitch_)) - top_row_;
    c.fill(Rect{tick_x(l, t0), l.grid.y + r0 * l.row_h, tick_x(l, t1) - tick_x(l, t0), (r1 - r0 + 1) * l.row_h},
           th.selection_fill);
  }

  // Notes: the track's colour, paler for quieter notes, outlined in its deep shade on paper.
  // Selected notes are solid in the deep shade (pale in the dark).
  for (const Note& n : clip->notes) {
    Rect r = note_rect(n.start, n.length, n.pitch);
    if (r.empty() || r.right() < l.grid.x || r.x > l.grid.right()) continue;
    const bool sel = contains(selection_, n.id);
    const Color fill = col.mix(th.tint_base, (127 - n.velocity) * 150 / 127);  // quieter: paler
    if (sel) {
      c.fill(r, deep);
    } else {
      c.fill(r, fill);
      if (!th.dark) c.stroke_rect(r, std::max(1, int(app_.u(1) + 0.5f)), deep);
    }
    if (n.num_locks > 0 || n.probability < 100 || n.glide) {
      const int d = std::max(2, int(app_.u(2.5f)));
      c.fill(Rect{r.x + d + line, r.y + (r.h - d) / 2, d, d}, sel ? fill : deep);
    }
  }

  // Keys (or note names, when folded to a scale; or the kit's sounds).
  const Track& track = p.tracks[size_t(app_.track())];
  if (kit_track(track)) {
    c.fill(l.keys, th.name_column);
    const Font& kf = Font::get(FontFace::CondensedSemiBold, app_.u(14));
    const float sp = app_.u(0.3f);
    for (int r = 0; r < visible_rows && top_row_ + r < int(rows_.size()); ++r) {
      const int pitch = rows_[size_t(top_row_ + r)];
      const int y = l.grid.y + r * l.row_h;
      std::string name = caps(slot_label(track, pitch));
      while (name.size() > 1 && kf.measure(name.c_str(), sp) > l.keys.w - app_.u(12)) name.pop_back();
      c.text(kf, l.keys.x + app_.u(8), kf.baseline_in(y, l.row_h - line), name.c_str(), th.text, sp);
      c.fill(Rect{l.keys.x, y + l.row_h - line, l.keys.w, line}, th.grid_beat);
    }
  } else if (!fold_) {
    draw_piano_keys(c, PianoKeysLayout{l.keys, rows_[size_t(top_row_)], visible_rows, l.row_h, app_.scale_value()}, th);
  } else {
    c.fill(l.keys, th.name_column);
    for (int r = 0; r < visible_rows && top_row_ + r < int(rows_.size()); ++r) {
      const int pitch = rows_[size_t(top_row_ + r)];
      const int y = l.grid.y + r * l.row_h;
      const bool root = ((pitch - p.key) % 12 + 12) % 12 == 0;
      const Font& f = root ? Font::get(FontFace::CondensedBold, app_.u(12)) : label;
      std::string name = note_name(pitch);
      c.text(f, l.keys.right() - app_.u(6) - f.measure(name.c_str()), f.baseline_in(y, l.row_h),
             name.c_str(), root ? th.text : th.text_secondary);
      c.hline(l.keys.x, l.keys.right(), y + l.row_h - 1, th.name_column_line);
    }
  }
  // The column lies on the grid like a sheet: a soft shadow over the grid's edge.
  c.vline(l.keys.right() - 1, content.y, l.keys.bottom(), th.grid_bar);
  draw_shadow(c, l.keys.right(), l.grid.y, l.grid.h, int(app_.u(6)), false, th.shadow_strength * 3 / 4);

  // Cursor: viewfinder corners around the cell (grey while the lane below has the focus; none
  // while the lane's cursor is on the clip's end line, past the last cell).
  {
    const int r = row_of(cursor_pitch_) - top_row_;
    const Clip* open = app_.open_clip();
    if (r >= 0 && r < visible_rows && !(open && cursor_ >= open->length)) {
      const int gap = std::max(1, int(app_.u(1)));
      Rect cur{tick_x(l, cursor_) + 1, l.grid.y + r * l.row_h + gap, l.cell_w - 1, l.row_h - 2 * gap};
      const Rect saved = c.clip();
      c.set_clip(saved.intersect(Rect{l.grid.x, content.y, l.grid.w, content.h}));
      draw_brackets(c, cur, lane_focus_ ? th.grid_bar : th.text, app_.u(1));
      c.set_clip(saved);
    }
  }

  if (!l.lane.empty()) draw_lane(c, l, *clip);

  // Playhead: an ink line with a marker in the ruler.
  if (last_playhead_x_ >= 0) {
    c.fill(Rect{last_playhead_x_, l.ruler.y + int(app_.u(2)), line, l.ruler.h + l.grid.h + l.lane.h - int(app_.u(2))},
           th.playhead_line);
    draw_marker(c, last_playhead_x_, l.ruler.y + int(app_.u(15)), int(app_.u(5)), th.playhead_line);
  }
}

void PianoRollView::draw_lane(Canvas& c, const Layout& l, const Clip& clip) {
  const Theme& th = app_.theme();
  const Color col = th.track_ink(int(app_.project().tracks[size_t(app_.track())].colour));
  const Tick s = snap();
  const Rect& r = l.lane;
  c.fill(l.lane_label, lane_focus_ ? th.chip : th.panel);
  c.fill(r, th.header);
  c.fill(Rect{l.lane_label.x, r.y, r.right() - l.lane_label.x, std::max(1, int(app_.u(1)))}, th.text);
  // The lane's name, spaced out if it fits, else tight, else on two lines (at a space), at the
  // largest size from 12 points down to 9 at which it fits (the column is narrow beside piano
  // keys); only at 9 is it shortened.
  const float room = l.lane_label.w - app_.u(10);
  const std::string full = caps(lane_name());
  const Font* fp = nullptr;
  float sp = 0;
  std::vector<std::string> lines;
  for (float pt : {12.0f, 11.0f, 10.0f, 9.0f}) {
    const Font& f = Font::get(FontFace::CondensedSemiBold, app_.u(pt));
    fp = &f;
    sp = f.measure(full.c_str(), app_.u(kCapsSpacing)) <= room ? app_.u(kCapsSpacing) : 0;
    lines = {full};
    if (f.measure(full.c_str(), sp) > room) {
      size_t cut = std::string::npos;  // the most words that fit on the first line
      for (size_t at = full.find(' '); at != std::string::npos; at = full.find(' ', at + 1))
        if (f.measure(full.substr(0, at).c_str(), sp) <= room) cut = at;
      if (cut != std::string::npos) lines = {full.substr(0, cut), full.substr(cut + 1)};
    }
    bool fits = true;
    for (const std::string& ln : lines) fits = fits && f.measure(ln.c_str(), sp) <= room;
    if (fits) break;
  }
  const Font& f = *fp;
  for (std::string& ln : lines)
    while (ln.size() > 1 && f.measure(ln.c_str(), sp) > room) ln.pop_back();
  const int name_line = int(app_.u(15));
  for (size_t i = 0; i < lines.size(); ++i)
    c.text(f, l.lane_label.x + app_.u(8), l.lane_label.y + int(app_.u(18)) + int(i) * name_line, lines[i].c_str(),
           lane_focus_ ? th.text : th.text_secondary, sp);
  const int value_y = l.lane_label.y + int(app_.u(34)) + int(lines.size() - 1) * name_line;
  // Under it, the value at the cursor: the lane's, else the track's own.
  if (lane_ > 0) {
    const Track& tr = app_.project().tracks[size_t(app_.track())];
    const Lane* ln = clip.lane(ParamId(lane_));
    const float v = ln && !ln->points.empty() ? ln->value_at(cursor_) : app_.project().track_param(app_.track(), ParamId(lane_));
    const Font& vf = Font::get(FontFace::Regular, app_.u(11));
    std::string text = format_track_param(tr, ParamId(lane_), v);
    while (text.size() > 1 && vf.measure(text.c_str()) > room) text.pop_back();
    c.text(vf, l.lane_label.x + app_.u(8), value_y, text.c_str(), th.text_secondary);
  }
  if (take_.on) {  // recording
    const Font& rf = Font::get(FontFace::CondensedSemiBold, app_.u(11));
    c.text(rf, l.lane_label.x + app_.u(8), l.lane_label.bottom() - int(app_.u(8)), "REC", th.warning, app_.u(kCapsSpacing));
  }
  const Rect plot = Rect{r.x, r.y + int(app_.u(6)), r.w, r.h - int(app_.u(10))};
  float lo, hi;
  lane_range(lo, hi);
  auto y_of = [&](float v) { return plot.bottom() - int((v - lo) / (hi - lo) * plot.h); };
  const Tick right_tick = scroll_ + Tick(int64_t(r.w) * s / l.cell_w) + s;
  // Beat lines, faintly.
  const Tick bar = app_.project().bar_ticks(), beat = app_.project().beat_ticks();
  for (Tick t = scroll_ / beat * beat; t < right_tick; t += beat) {
    int x = tick_x(l, t);
    if (x >= r.x) c.vline(x, r.y + 1, r.bottom(), t % bar == 0 ? th.grid_beat : th.grid_step);
  }
  if (lane_ == 0) {
    // A bar per note, as tall as its velocity.
    const int w = std::max(2, int(app_.u(3)));
    for (const Note& n : clip.notes) {
      const int x = tick_x(l, n.start);
      if (x < r.x || x > r.right()) continue;
      const int y = y_of(n.velocity);
      c.fill(Rect{x + 1, y, w, plot.bottom() - y}, col);
      c.fill(Rect{x + 1 - w / 2, y - w / 2, 2 * w, w}, col);
    }
  } else {
    const Lane* lane = clip.lane(ParamId(lane_));
    if (!lane) {
      // No automation yet: the track's setting, as a flat line.
      const int y = y_of(app_.project().track_param(app_.track(), ParamId(lane_)));
      for (int x = r.x; x < r.right(); x += int(app_.u(6))) c.hline(x, std::min(r.right(), x + int(app_.u(3))), y, th.grid_bar);
    } else {
      int px = -1, py = 0;
      for (int x = r.x; x < r.right(); x += 2) {
        const Tick t = scroll_ + Tick(int64_t(x - r.x) * s / l.cell_w);
        if (t > clip.length) break;
        const int y = y_of(lane->value_at(t));
        if (px >= 0) c.line(float(px), float(py), float(x), float(y), col);
        px = x, py = y;
      }
      const int d = std::max(3, int(app_.u(3)));
      for (const LanePoint& pt : lane->points) {
        const int x = tick_x(l, pt.tick);
        if (x < r.x - d || x > r.right()) continue;
        c.fill(Rect{x - d, y_of(pt.value) - d, 2 * d, 2 * d}, col);
      }
    }
  }
  // Past the clip's end.
  const int end_x = tick_x(l, clip.length);
  if (end_x < r.right()) c.fill(Rect{std::max(end_x, r.x), r.y + 1, r.right() - std::max(end_x, r.x), r.h - 1}, th.clip_end_shade);
  // The cursor's column, when the lane has focus.
  if (lane_focus_) {
    const int x = tick_x(l, cursor_);
    if (cursor_ >= clip.length) {  // on the end line: narrow, astride it
      const int w = int(app_.u(10));
      draw_brackets(c, Rect{x - w / 2, r.y + int(app_.u(5)), w, r.h - int(app_.u(10))}, th.text, app_.u(1));
    } else {
      draw_brackets(c, Rect{x + 1, r.y + int(app_.u(5)), l.cell_w - 1, r.h - int(app_.u(10))}, th.text, app_.u(1));
    }
  }
}

// --- The pointer -------------------------------------------------------------------------------

int PianoRollView::row_at(const Layout& l, int y) const {
  if (y < l.grid.y || y >= l.grid.bottom()) return -1;
  const int r = top_row_ + (y - l.grid.y) / l.row_h;
  return r < int(rows_.size()) ? r : -1;
}

Tick PianoRollView::tick_at(const Layout& l, int x) const {
  return scroll_ + Tick(int64_t(x - l.grid.x) * snap() / l.cell_w);
}

Rect PianoRollView::cell_rect(Tick t, int pitch) const {
  const Layout l = layout();
  const int r = row_of(pitch) - top_row_;
  if (r < 0) return Rect{};
  return Rect{tick_x(l, t), l.grid.y + r * l.row_h, l.cell_w, l.row_h}.intersect(l.grid);
}

const Note* PianoRollView::note_at(const Layout& l, int x, int y, bool touch, bool& at_end) const {
  at_end = false;
  const Clip* clip = app_.open_clip();
  const int r = row_at(l, y);
  if (!clip || r < 0 || x < l.grid.x || x >= l.grid.right()) return nullptr;
  const int pitch = rows_[size_t(r)];
  // The right end takes a few pixels either side (a fingertip's worth for a finger), but never
  // more than a third of the note, so a short one can still be moved.
  const int reach = int(app_.u(touch ? 10 : 4));
  const Note* best = nullptr;
  for (const Note& n : clip->notes) {
    if (n.pitch != pitch) continue;
    const int x0 = tick_x(l, n.start), x1 = tick_x(l, n.start + n.length);
    const int end_w = std::min(reach, std::max(1, (x1 - x0) / 3));
    if (x < x0 || x >= x1 + end_w) continue;
    if (!best || n.start > best->start) {
      best = &n;
      at_end = x >= x1 - end_w;
    }
  }
  return best;
}

void PianoRollView::scroll_by(const Layout& l, float rows, float cells) {
  const Clip* clip = app_.open_clip();
  scroll_rows_ += rows;
  scroll_cells_ += cells;
  const int dr = int(scroll_rows_), dc = int(scroll_cells_);
  scroll_rows_ -= float(dr);
  scroll_cells_ -= float(dc);
  if (!dr && !dc) return;
  const int visible_rows = std::max(1, l.grid.h / l.row_h);
  top_row_ = std::max(0, std::min(top_row_ + dr, int(rows_.size()) - visible_rows));
  const Tick s = snap();
  const Tick last = clip ? std::max<Tick>(0, (clip->length - 1) / s * s) : 0;
  scroll_ = std::max<Tick>(0, std::min(last, scroll_ + Tick(dc) * s));
  app_.invalidate(app_.content_rect());
}

void PianoRollView::select_area(Tick t0, Tick t1, int pitch0, int pitch1, bool add) {
  const Clip* clip = app_.open_clip();
  if (!clip) return;
  if (!add) selection_.clear();
  for (const Note& n : clip->notes)
    if (n.pitch >= pitch0 && n.pitch <= pitch1 && n.start < t1 && n.start + n.length > t0 && !contains(selection_, n.id))
      selection_.push_back(n.id);
}

void PianoRollView::pointer_lane(const Layout& l, int x, int y, bool remove) {
  Clip* clip = app_.open_clip();
  if (!clip || l.lane.empty()) return;
  const Tick s = snap();
  x = std::max(l.lane.x, std::min(l.lane.right() - 1, x));
  const Tick t = std::max<Tick>(0, tick_at(l, x) / s * s);
  if (t >= clip->length) return;
  cursor_ = t;
  float lo, hi;
  lane_range(lo, hi);
  // As drawn: the plot inside the strip, low values at the bottom.
  const Rect plot{l.lane.x, l.lane.y + int(app_.u(6)), l.lane.w, l.lane.h - int(app_.u(10))};
  const float frac = std::max(0.0f, std::min(1.0f, float(plot.bottom() - y) / float(std::max(1, plot.h))));
  const float v = lo + frac * (hi - lo);
  EditHistory& h = app_.history();
  if (lane_ == 0) {
    for (const Note& n : std::vector<Note>(clip->notes))
      if (n.start >= t && n.start < t + s) {
        Note copy = n;
        copy.velocity = remove ? 100 : uint8_t(std::max(1, std::min(127, int(v + 0.5f))));
        h.change_note(clip->id, copy);
      }
  } else {
    const ParamId id = ParamId(lane_);
    Clip copy = *clip;
    Lane* lane = copy.lane(id);
    if (remove) {
      if (!lane) return;
      lane->remove_point(t);
      if (lane->points.empty()) copy.lanes.erase(copy.lanes.begin() + (lane - copy.lanes.data()));
    } else {
      if (!lane) {
        if (copy.lanes.size() >= size_t(kMaxLanesPerClip)) {
          app_.message("Up to 8 lanes per clip");
          return;
        }
        copy.lanes.push_back(Lane{id, {}});
        lane = &copy.lanes.back();
      }
      lane->set_point(t, v);
    }
    h.change_clip(copy);
  }
  app_.invalidate(app_.content_rect());
}

void PianoRollView::pointer_tap(const Layout& l, const Gesture& g) {
  // A finger's tap on an empty cell adds a note (a mouse adds it on the press).
  if (!pressed_empty_) return;
  pressed_empty_ = false;
  Clip* clip = app_.open_clip();
  const int r = row_at(l, g.y);
  if (!clip || r < 0) return;
  const Tick s = snap();
  const Tick t = std::max<Tick>(0, tick_at(l, g.x) / s * s);
  if (t >= clip->length) return;
  cursor_ = t;
  cursor_pitch_ = rows_[size_t(r)];
  Note n;
  n.start = t;
  n.length = std::max<Tick>(1, std::min(last_length_, clip->length - t));
  n.pitch = uint8_t(cursor_pitch_);
  const uint32_t id = app_.history().add_note(clip->id, n);
  selection_ = {id};
  tap_added_ = id;
  audition(cursor_pitch_);
  app_.invalidate(app_.content_rect());
}

void PianoRollView::let_go() {
  end_take();
  if (key_held_ >= 0 && key_track_ >= 0 && key_track_ < int(app_.project().tracks.size()))
    app_.engine().live_note(key_track_, uint8_t(key_held_), 0);
  key_held_ = key_track_ = -1;
}

void PianoRollView::pointer(const Gesture& g) {
  const Layout l = layout();
  const Rect content = app_.content_rect();
  EditHistory& h = app_.history();
  auto end_group = [&] {
    if (pointer_group_) h.end_group();
    pointer_group_ = false;
  };
  auto begin_group = [&] {
    if (!pointer_group_) h.begin_group();
    pointer_group_ = true;
  };
  Clip* clip = app_.open_clip();

  switch (g.kind) {
    case Gesture::Press: {
      pressed_empty_ = pressed_lane_ = false;
      drag_note_ = 0;
      if (!content.contains(g.x, g.y)) return;
      if (!clip) {  // nothing to edit yet: a one-bar clip, as A makes
        if (g.button != 1) return;
        const int track = app_.track();
        Tick at = 0;
        for (const Placement& pl : app_.project().tracks[size_t(track)].arrangement) at = std::max(at, pl.start + pl.length);
        h.add_clip(track, app_.project().bar_ticks(), app_.project().round_up_to_bar(at));
        app_.message("New clip");
        return;
      }
      const Tick s = snap();
      if (!l.lane.empty() && (l.lane.contains(g.x, g.y) || l.lane_label.contains(g.x, g.y))) {
        lane_focus_ = true;
        if (!l.lane.contains(g.x, g.y)) {
          app_.invalidate(content);
          return;
        }
        pressed_lane_ = true;
        begin_group();
        pointer_lane(l, g.x, g.y, g.button == 2);
        return;
      }
      if (lane_focus_) {
        lane_focus_ = false;
        clamp_cursor();
        app_.invalidate(content);
      }
      if (l.keys.contains(g.x, g.y)) {  // a key: its note, while held, as a MIDI keyboard's (playing or not)
        const int r = row_at(l, g.y);
        if (r >= 0) {
          let_go();
          cursor_pitch_ = rows_[size_t(r)];
          key_held_ = cursor_pitch_;
          key_track_ = app_.track();
          app_.engine().live_note(key_track_, uint8_t(key_held_), 100);
          app_.invalidate(content);
        }
        return;
      }
      if (l.ruler.contains(g.x, g.y)) {  // the ruler: the cursor to that step, and playback, if playing
        const Tick t = std::max<Tick>(0, tick_at(l, g.x) / s * s);
        if (t < clip->length) {
          cursor_ = t;
          if (app_.engine().playing()) app_.play_from(cursor_song_position());
        }
        app_.invalidate(content);
        return;
      }
      if (!l.grid.contains(g.x, g.y)) return;
      const int r = row_at(l, g.y);
      if (r < 0) return;
      const Tick t = std::max<Tick>(0, tick_at(l, g.x) / s * s);
      bool at_end = false;
      const Note* n = note_at(l, g.x, g.y, g.touch(), at_end);
      cursor_pitch_ = rows_[size_t(r)];
      if (t < clip->length) cursor_ = t;
      if (n) {
        const uint32_t id = n->id;
        // A right-click, or the second of a double click: deleted (with the selection, if it's in it).
        if (g.button == 2 || (g.taps == 2 && id != tap_added_)) {
          const bool in_sel = contains(selection_, id);
          std::vector<uint32_t> ids = in_sel ? selection_ : std::vector<uint32_t>{id};
          h.begin_group();
          for (uint32_t i : ids)
            if (clip->find(i)) h.remove_note(clip->id, i);
          h.end_group();
          for (uint32_t i : ids) selection_.erase(std::remove(selection_.begin(), selection_.end(), i), selection_.end());
          if (ids.size() > 1) app_.message("Deleted " + std::to_string(ids.size()) + " notes");
          tap_added_ = 0;
          app_.invalidate(content);
          return;
        }
        if (g.shift) {  // in the selection, or out of it again
          if (contains(selection_, id)) selection_.erase(std::find(selection_.begin(), selection_.end(), id));
          else selection_.push_back(id);
        } else if (!contains(selection_, id)) {
          selection_ = {id};
        }
        last_length_ = n->length;
        drag_note_ = id;
        drag_add_ = at_end;  // held for DragStart: its end, to change its length
        audition(n->pitch);
        tap_added_ = 0;
        app_.invalidate(content);
        return;
      }
      if (g.button == 2) {  // a right-click on an empty cell: nothing selected (a right-drag: an area)
        selection_.clear();
        app_.invalidate(content);
        return;
      }
      tap_added_ = 0;
      // An empty cell: a note, at once, from a mouse; a finger waits for its tap (it may be
      // scrolling). Shift: no note, the start of an area.
      if (g.touch() || g.shift || t >= clip->length) {
        pressed_empty_ = g.touch() && !g.shift;
        app_.invalidate(content);
        return;
      }
      begin_group();
      Note nn;
      nn.start = t;
      nn.length = std::max<Tick>(1, std::min(last_length_, clip->length - t));
      nn.pitch = uint8_t(cursor_pitch_);
      const uint32_t id = h.add_note(clip->id, nn);
      selection_ = {id};
      tap_added_ = drag_note_ = id;
      drag_add_ = true;  // a drag from here draws its length
      audition(cursor_pitch_);
      app_.invalidate(content);
      return;
    }
    case Gesture::Tap:
      let_go();
      if (clip) pointer_tap(l, g);
      end_group();
      pressed_lane_ = false;
      return;
    case Gesture::LongPress:
      pressed_empty_ = false;  // a long press on an empty cell: an area, not a note
      return;
    case Gesture::DragStart: {
      drag_ = Drag::None;
      pressed_empty_ = false;
      if (key_held_ >= 0) {  // from key to key
        drag_ = Drag::Keys;
        return;
      }
      if (!clip || !content.contains(g.start_x, g.start_y)) return;
      if (pressed_lane_) {
        drag_ = Drag::Lane;
        return;
      }
      if (!l.grid.contains(g.start_x, g.start_y)) return;
      if (drag_note_ && clip->find(drag_note_)) {
        // The note it took hold of, with the rest of the selection if it's in it.
        drag_notes_.clear();
        const std::vector<uint32_t> ids = contains(selection_, drag_note_) ? selection_ : std::vector<uint32_t>{drag_note_};
        for (uint32_t id : ids)
          if (const Note* n = clip->find(id)) drag_notes_.push_back(*n);
        drag_ = drag_add_ ? Drag::Resize : Drag::Move;
        drag_dt_ = 0;
        drag_rows_ = 0;
        begin_group();
        return;
      }
      // Over empty cells: an area, from Shift or the right button (a plain press drew a note), or
      // a finger's long press; a finger otherwise scrolls.
      if (g.touch() && !g.long_press) {
        drag_ = Drag::Scroll;
        return;
      }
      drag_ = Drag::Area;
      drag_add_ = false;
      area_ = true;
      y_anchor_tick_ = std::max<Tick>(0, tick_at(l, g.start_x) / snap() * snap());
      const int r = row_at(l, g.start_y);
      y_anchor_pitch_ = r >= 0 ? rows_[size_t(r)] : cursor_pitch_;
      return;
    }
    case Gesture::Drag: {
      if (!clip) return;
      const Tick s = snap();
      switch (drag_) {
        case Drag::None:
          return;
        case Drag::Keys: {
          const int r = row_at(l, std::max(l.grid.y, std::min(l.grid.bottom() - 1, g.y)));
          if (r < 0 || rows_[size_t(r)] == key_held_ || key_held_ < 0) return;
          app_.engine().live_note(key_track_, uint8_t(key_held_), 0);
          key_held_ = cursor_pitch_ = rows_[size_t(r)];
          app_.engine().live_note(key_track_, uint8_t(key_held_), 100);
          app_.invalidate(content);
          return;
        }
        case Drag::Lane:
          pointer_lane(l, g.x, g.y, false);
          return;
        case Drag::Scroll:
          scroll_by(l, -float(g.dy) / l.row_h, -float(g.dx) / l.cell_w);
          return;
        case Drag::Area: {
          const int x = std::max(l.grid.x, std::min(l.grid.right() - 1, g.x));
          const int y = std::max(l.grid.y, std::min(l.grid.bottom() - 1, g.y));
          const Tick last = std::max<Tick>(0, (clip->length - 1) / s * s);
          cursor_ = std::max<Tick>(0, std::min(last, tick_at(l, x) / s * s));
          const int r = row_at(l, y);
          if (r >= 0) cursor_pitch_ = rows_[size_t(r)];
          app_.invalidate(content);
          return;
        }
        case Drag::Move:
        case Drag::Resize: {
          // Whole grid steps and rows from where it was taken hold of (notes off the grid stay off
          // it by as much).
          const int cells = int(std::floor(float(g.x - g.start_x) / l.cell_w + 0.5f));
          const int rows = -int(std::floor(float(g.y - g.start_y) / l.row_h + 0.5f));
          const Tick dt = Tick(cells) * s;
          if (drag_ == Drag::Resize) {
            if (dt == drag_dt_) return;
            drag_dt_ = dt;
            for (const Note& orig : drag_notes_) {
              if (!clip->find(orig.id)) continue;
              Note n = *clip->find(orig.id);
              n.length = std::max(std::min(orig.length, s), std::min(orig.length + dt, clip->length - orig.start));
              if (orig.id == drag_note_) last_length_ = n.length;
              h.change_note(clip->id, n);
              clip = app_.open_clip();
            }
          } else {
            if (dt == drag_dt_ && rows == drag_rows_) return;
            bool time_ok = true;
            for (const Note& orig : drag_notes_)
              if (orig.start + dt < 0 || orig.start + orig.length + dt > clip->length) time_ok = false;
            const Tick use_dt = time_ok ? dt : drag_dt_;
            const bool pitch_changed = rows != drag_rows_;
            for (const Note& orig : drag_notes_) {
              if (!clip->find(orig.id)) continue;
              Note n = *clip->find(orig.id);
              n.start = orig.start + use_dt;
              n.pitch = uint8_t(shifted_pitch(orig.pitch, rows, false));
              h.change_note(clip->id, n);
              clip = app_.open_clip();
            }
            drag_dt_ = use_dt;
            drag_rows_ = rows;
            if (const Note* held = clip->find(drag_note_)) {
              cursor_ = held->start / s * s;
              cursor_pitch_ = held->pitch;
              if (pitch_changed) audition(held->pitch);
            }
          }
          selection_.clear();
          for (const Note& orig : drag_notes_) selection_.push_back(orig.id);
          rebuild_rows();
          app_.invalidate(content);
          return;
        }
      }
      return;
    }
    case Gesture::DragEnd:
    case Gesture::Cancel: {
      if (drag_ == Drag::Area && clip && g.kind == Gesture::DragEnd) {
        const Tick s = snap();
        const Tick t0 = std::min(y_anchor_tick_, cursor_), t1 = std::max(y_anchor_tick_, cursor_) + s;
        const int p0 = std::min(y_anchor_pitch_, cursor_pitch_), p1 = std::max(y_anchor_pitch_, cursor_pitch_);
        select_area(t0, t1, p0, p1, drag_add_);
        app_.message(std::to_string(selection_.size()) + " selected");
      }
      area_ = false;
      drag_ = Drag::None;
      drag_note_ = 0;
      pressed_lane_ = false;
      let_go();
      end_group();
      app_.invalidate(content);
      return;
    }
    case Gesture::Wheel:
      if (!content.contains(g.x, g.y)) return;
      // Away from the user: up the rows (Shift, or a sideways wheel: back in time).
      if (g.shift) scroll_by(l, 0, -g.wheel_y * 2);
      else scroll_by(l, -g.wheel_y * 3, g.wheel_x * 2);
      return;
    case Gesture::Pan:
      if (content.contains(g.x, g.y)) scroll_by(l, -float(g.dy) / l.row_h, -float(g.dx) / l.cell_w);
      return;
    case Gesture::Pinch: {
      if (!content.contains(g.x, g.y) || g.scale <= 0) return;
      // Spread: a finer grid (the same cell width, so everything grows); pinched: coarser.
      pinch_ += std::log(g.scale);
      const float step = std::log(1.35f);
      int by = 0;
      while (pinch_ >= step) pinch_ -= step, ++by;
      while (pinch_ <= -step) pinch_ += step, --by;
      if (!by) return;
      const int was = snap_index_;
      snap_index_ = std::max(0, std::min(kNumSnaps - 1, snap_index_ + by));
      if (snap_index_ != was) {
        app_.message(std::string("Grid: ") + kSnaps[snap_index_].name);
        cursor_ = cursor_ / snap() * snap();
        keep_cursor_visible(layout());
        app_.invalidate(content);
      }
      return;
    }
  }
}

}  // namespace twill
