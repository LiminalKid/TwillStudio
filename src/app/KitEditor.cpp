// The kit editor: a drum kit's sixteen pads across the screen, pad 1 at the bottom left as on drum
// machines, and the chosen pad's sample and settings beside them. Opened from the Sound page's
// Edit kit row, or by tapping a pad there. The d-pad chooses a pad, Y plays it, A chooses its
// sample, X opens its settings, B goes back; Select + Y copies a pad and Select + R pastes it.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "app/InstrumentView.h"
#include "app/Paper.h"
#include "engine/Engine.h"
#include "engine/Sample.h"

namespace twill {

namespace {

constexpr float kText = 13, kSmall = 11;

std::string base_name(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool audio_name(const std::string& name) {
  std::string lower = name;
  for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
  for (const char* ext : {".wav", ".aif", ".aiff", ".flac"}) {
    const size_t n = std::strlen(ext);
    if (lower.size() > n && lower.compare(lower.size() - n, n, ext) == 0) return true;
  }
  return false;
}

std::string pad_note(int i) {
  static const char* const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const int n = kKitFirstNote + i;
  return std::string(names[n % 12]) + std::to_string(n / 12 - 1);
}

std::string pad_title(int i) { return "Pad " + std::to_string(i + 1) + " (" + pad_note(i) + ")"; }

std::string percent_or_off(float v) {
  if (v <= 0) return "Off";
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v * 100);
  return b;
}

}  // namespace

// --- Opening and closing ---------------------------------------------------------------------------

void InstrumentView::open_kit_editor(int pad) {
  if (pad >= 0 && pad < kKitSlots) kit_slot_ = pad;
  kit_open_ = true;
  app_.invalidate(app_.content_rect());
}

void InstrumentView::close_kit_editor() {
  if (!kit_open_) return;
  kit_open_ = false;
  kit_wave_.reset();
  app_.invalidate(app_.content_rect());
}

void InstrumentView::kit_tick() {
  // The track shown isn't a kit now (another track, or its engine changed): put away.
  const Track& t = app_.project().tracks[size_t(app_.track())];
  if (t.instrument != InstrumentType::Sampler || t.sampler.mode != SamplerMode::Kit) close_kit_editor();
}

// --- Changes ------------------------------------------------------------------------------------

void InstrumentView::play_pad(int i) {
  if (i < 0 || i >= kKitSlots) return;
  app_.audition(app_.track(), kKitFirstNote + i);
}

void InstrumentView::choose_pad_sample(int i) {
  const std::string cur = app_.project().tracks[size_t(app_.track())].sampler.kit[i].sample;
  open_browser([this, i](const std::string& path) { change_track([&](Track& tr) { tr.sampler.kit[i].sample = path; }); },
               cur);
}

void InstrumentView::fill_pads(int i, const std::string& path) {
  Platform& p = app_.platform();
  const std::string data = p.data_dir();
  const std::string full = !path.empty() && path[0] == '/' ? path : data + path;
  const std::string dir = full.substr(0, full.find_last_of('/') + 1);
  const std::string rel = dir.compare(0, data.size(), data) == 0 ? dir.substr(data.size()) : dir;
  std::vector<Platform::DirEntry> entries;
  std::vector<std::string> names;
  if (p.list_dir(dir.c_str(), entries))
    for (const Platform::DirEntry& e : entries)
      if (!e.is_dir && audio_name(e.name)) names.push_back(e.name);
  std::sort(names.begin(), names.end());  // as the browser lists them
  auto from = std::find(names.begin(), names.end(), base_name(full));
  if (from == names.end()) names = {base_name(full)}, from = names.begin();
  std::vector<std::string> put;
  for (auto it = from; it != names.end() && i + int(put.size()) < kKitSlots; ++it) put.push_back(rel + *it);
  change_track([i, put](Track& tr) {
    for (size_t n = 0; n < put.size(); ++n) tr.sampler.kit[size_t(i) + n].sample = put[n];
  });
  std::string folder = rel;
  while (!folder.empty() && folder.back() == '/') folder.pop_back();
  folder = base_name(folder);
  const int last = i + int(put.size());
  app_.message(put.size() == 1 ? "Pad " + std::to_string(i + 1) + " filled: no more samples after it in " + folder
                               : "Pads " + std::to_string(i + 1) + " to " + std::to_string(last) + " filled from " + folder);
}

void InstrumentView::kit_copy_paste(bool copy) {
  if (!kit_open_ || browser_open_ || recorder_open_) return;
  const int i = kit_slot_;
  const Track& t = app_.project().tracks[size_t(app_.track())];
  if (copy) {
    kit_clip_ = t.sampler.kit[i];
    kit_clip_full_ = true;
    app_.message("Copied pad " + std::to_string(i + 1));
    return;
  }
  if (!kit_clip_full_) {
    app_.message("Nothing copied yet: Select + Y copies a pad");
    return;
  }
  const KitSlot clip = kit_clip_;
  change_track([i, clip](Track& tr) { tr.sampler.kit[i] = clip; });
  app_.message("Pasted into pad " + std::to_string(i + 1));
  app_.invalidate(app_.content_rect());
}

// --- The panel (X) -----------------------------------------------------------------------------

std::vector<InspectorField> InstrumentView::pad_fields(int i) {
  App& app = app_;
  const int track = app_.track();
  auto pad = [&app, track, i]() -> const KitSlot& { return app.project().tracks[size_t(track)].sampler.kit[i]; };
  std::vector<InspectorField> out;
  {
    InspectorField f{"Sample", [pad] { return pad().sample.empty() ? std::string("(empty)") : base_name(pad().sample); },
                     nullptr, [this, i] {
                       app_.close_inspector();
                       choose_pad_sample(i);
                     }};
    f.opens = true;
    f.help = "The sample this pad plays. Press A to choose one.";
    out.push_back(f);
  }
  if (app_.platform().capture_available()) {
    InspectorField f{"Record", [] { return std::string("press A"); }, nullptr, [this, i] {
                       app_.close_inspector();
                       open_recorder(i);
                     }};
    f.opens = true;
    f.help = "Records a new sample for this pad.";
    out.push_back(f);
  }
  // The pad's numbers: each a setting Left/Right change (R held: bigger steps).
  struct Number {
    const char* label;
    float KitSlot::*member;
    float lo, hi, step, coarse;
    const char* help;
  };
  for (Number n : {Number{"Tune", &KitSlot::tune, -24, 24, 1, 12, "Repitches this pad, in semitones."},
                   Number{"Level", &KitSlot::level, 0, 1, 0.02f, 0.1f, "This pad's volume."},
                   Number{"Pan", &KitSlot::pan, -1, 1, 0.05f, 0.25f, "Where this pad sits, left to right."}}) {
    InspectorField f{n.label,
                     [pad, n] {
                       const float v = pad().*(n.member);
                       char b[24];
                       if (n.member == &KitSlot::tune) std::snprintf(b, sizeof b, "%+.0f st", v);
                       else if (n.member == &KitSlot::pan)
                         std::snprintf(b, sizeof b, "%s", std::fabs(v) < 0.005f ? "C" : (v < 0 ? "L" : "R"));
                       else std::snprintf(b, sizeof b, "%.0f%%", v * 100);
                       std::string s = b;
                       if (n.member == &KitSlot::pan && std::fabs(v) >= 0.005f) s += std::to_string(int(std::lround(std::fabs(v) * 100)));
                       return s;
                     },
                     [this, i, n](int step, bool coarse) {
                       change_track([&](Track& tr) {
                         float& v = tr.sampler.kit[i].*(n.member);
                         v = std::max(n.lo, std::min(n.hi, v + step * (coarse ? n.coarse : n.step)));
                       });
                     }};
    f.help = n.help;
    out.push_back(f);
  }
  {
    InspectorField f{"Choke group",
                     [pad] { return pad().choke ? std::to_string(pad().choke) : std::string("None"); },
                     [this, i](int step, bool) {
                       change_track([&](Track& tr) { tr.sampler.kit[i].choke = std::max(0, std::min(4, tr.sampler.kit[i].choke + step)); });
                     }};
    f.help = "Pads in the same group cut each other off, like an open and closed hi-hat.";
    out.push_back(f);
  }
  {
    InspectorField f{"Attack", [pad] { return format_param(kParamAttack, pad().attack); },
                     [this, i](int step, bool coarse) {
                       change_track([&](Track& tr) {
                         float& v = tr.sampler.kit[i].attack;
                         v = std::max(0.0f, std::min(1.0f, v + step * (coarse ? 0.1f : 0.02f)));
                       });
                     }};
    f.help = "Fades this pad in, softening its hit.";
    out.push_back(f);
  }
  {
    InspectorField f{"Decay",
                     [pad] {
                       const float secs = kit_decay_seconds(pad().decay);
                       if (secs <= 0) return std::string("Full");
                       char b[24];
                       if (secs < 1) std::snprintf(b, sizeof b, "%.0f ms", secs * 1000);
                       else std::snprintf(b, sizeof b, "%.1f s", secs);
                       return std::string(b);
                     },
                     [this, i](int step, bool coarse) {
                       change_track([&](Track& tr) {
                         float& v = tr.sampler.kit[i].decay;
                         v = std::max(0.0f, std::min(1.0f, v + step * (coarse ? 0.1f : 0.02f)));
                       });
                     }};
    f.help = "Cuts this pad short. Full lets the whole sample play.";
    out.push_back(f);
  }
  for (Number n : {Number{"Reverb", &KitSlot::send_reverb, 0, 1, 0.02f, 0.1f, nullptr},
                   Number{"Delay", &KitSlot::send_delay, 0, 1, 0.02f, 0.1f, nullptr},
                   Number{"Chorus", &KitSlot::send_chorus, 0, 1, 0.02f, 0.1f, nullptr}}) {
    InspectorField f{n.label, [pad, n] { return percent_or_off(pad().*(n.member)); },
                     [this, i, n](int step, bool coarse) {
                       change_track([&](Track& tr) {
                         float& v = tr.sampler.kit[i].*(n.member);
                         v = std::max(n.lo, std::min(n.hi, v + step * (coarse ? n.coarse : n.step)));
                       });
                     }};
    f.help = "Sends this pad to the effect, on top of the track's own send.";
    out.push_back(f);
  }
  {
    InspectorField f{"Fill from a folder", [] { return std::string("press A"); }, nullptr, [this, i] {
                       app_.close_inspector();
                       const std::string cur = app_.project().tracks[size_t(app_.track())].sampler.kit[i].sample;
                       open_browser([this, i](const std::string& path) { fill_pads(i, path); }, cur);
                     }};
    f.opens = true;
    f.help = "Choose a sample: it goes in this pad, and the samples after it in its folder fill the pads after this one.";
    out.push_back(f);
  }
  {
    InspectorField f{"Clear this pad", [] { return std::string("press A"); }, nullptr, [this, i] {
                       change_track([i](Track& tr) { tr.sampler.kit[i] = KitSlot{}; });
                       app_.close_inspector();
                       app_.message("Pad " + std::to_string(i + 1) + " cleared");
                     }};
    f.help = "Empties this pad and puts its settings back as they start.";
    out.push_back(f);
  }
  return out;
}

void InstrumentView::kit_panel() {
  const int i = kit_slot_;
  app_.open_inspector(pad_title(i), pad_fields(i));
  app_.set_inspector_y([this, i] { play_pad(i); });
}

// --- Input --------------------------------------------------------------------------------------

void InstrumentView::kit_input() {
  const InputTracker& in = app_.input();
  if (in.pressed(kB)) return close_kit_editor();
  if (in.pressed(kX)) return kit_panel();
  if (in.pressed(kA)) return choose_pad_sample(kit_slot_);
  if (in.pressed(kY)) play_pad(kit_slot_);
  // The d-pad moves through the grid as it's drawn (pad 1 bottom left), stopping at the edges.
  const int col = kit_slot_ % 4, row = kit_slot_ / 4;
  int to = kit_slot_;
  if (in.pressed_or_repeat(kLeft) && col > 0) to = kit_slot_ - 1;
  if (in.pressed_or_repeat(kRight) && col < 3) to = kit_slot_ + 1;
  if (in.pressed_or_repeat(kUp) && row < 3) to = kit_slot_ + 4;
  if (in.pressed_or_repeat(kDown) && row > 0) to = kit_slot_ - 4;
  if (to != kit_slot_) {
    kit_slot_ = to;
    app_.invalidate(app_.content_rect());
  }
}

std::vector<Hint> InstrumentView::kit_hints() const {
  // Most needed first: the bar shows as many as fit.
  return {{"D-pad", "pad"},  {"Y", "play"},         {"A", "sample"},     {"X", "pad settings"},
          {"B", "back"},     {"Sel+Y", "copy pad"}, {"Sel+R", "paste"}};
}

// --- The pointer ---------------------------------------------------------------------------------

void InstrumentView::pointer_kit(const Gesture& g) {
  if (g.kind != Gesture::Tap || g.button != 1) return;
  for (int i = 0; i < kKitSlots; ++i) {
    if (!pad_cell(kit_editor_grid_, i).contains(g.x, g.y)) continue;
    kit_slot_ = i;
    app_.invalidate(app_.content_rect());
    if (g.taps == 2) choose_pad_sample(i);  // a double tap: its sample
    else play_pad(i);
    return;
  }
}

// --- Drawing ------------------------------------------------------------------------------------

void InstrumentView::draw_kit_editor(Canvas& c, const Rect& r) {
  const Theme& th = app_.theme();
  const Track& t = app_.project().tracks[size_t(app_.track())];
  const int i = std::max(0, std::min(kKitSlots - 1, kit_slot_));
  const KitSlot& k = t.sampler.kit[i];
  c.fill(r, th.background);
  const Font& f = Font::get(FontFace::CondensedSemiBold, app_.u(kText));
  const Font& fb = Font::get(FontFace::CondensedBold, app_.u(kText + 2));
  const Font& small = Font::get(FontFace::Regular, app_.u(kSmall + 1));
  const float sp = app_.u(kCapsSpacing);
  const int pad = int(app_.u(12)), head_h = int(app_.u(30));

  // Heading: the screen, then the chosen pad and its sample on the right.
  const int base = fb.baseline_in(r.y, head_h);
  const float after = c.text(fb, r.x + pad, base, "EDIT KIT", th.text, sp);
  const std::string info = pad_title(i);
  c.text(f, r.right() - pad - f.measure(info.c_str()), base, info.c_str(), th.text, 0);
  const std::string kit_name = fit_text(f, t.name, r.right() - pad - f.measure(info.c_str()) - app_.u(16) - (after + app_.u(12)));
  c.text(f, after + app_.u(12), base, kit_name.c_str(), th.text_secondary, 0);

  // The pads on the left, as square as the room allows.
  const Rect body{r.x, r.y + head_h, r.w, r.h - head_h};
  const int gw = std::min(body.w * 58 / 100, body.h * 5 / 4);
  kit_editor_grid_ = Rect{body.x + int(app_.u(2)), body.y, gw, body.h};
  draw_pads(c, kit_editor_grid_, t, i, true);

  // The chosen pad on the right: its sample, and its settings at a glance (X changes them).
  const int x0 = kit_editor_grid_.right() + int(app_.u(8)), w = r.right() - pad - x0;
  int y = body.y + int(app_.u(10));
  const Font& name_f = Font::get(FontFace::SemiBold, app_.u(kText));
  std::shared_ptr<const SampleData> s = k.sample.empty() ? nullptr : app_.load_sample(k.sample);
  // The name, and on the right its length (or why there's no waveform).
  std::string len;
  if (s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f s", s->frames / 48000.0);
    len = b;
  } else if (!k.sample.empty()) {
    len = "not found";
  }
  const float len_w = small.measure(len.c_str());
  const std::string name = fit_text(name_f, k.sample.empty() ? std::string("Empty: press A for a sample") : base_name(k.sample),
                                    float(w) - len_w - app_.u(10));
  c.text(name_f, x0, y + int(app_.u(12)), name.c_str(), k.sample.empty() ? th.text_secondary : th.text);
  c.text(small, x0 + w - len_w, y + int(app_.u(12)), len.c_str(), th.text_secondary);
  y += int(app_.u(22));
  // The waveform takes what the settings leave (all nine shown), up to a size.
  const int row_h = int(app_.u(21));
  int numbers = 0;
  const std::vector<InspectorField> fields = pad_fields(i);
  for (const InspectorField& fl : fields) numbers += fl.adjust ? 1 : 0;
  const int wave_h = std::min(int(app_.u(64)), body.bottom() - y - numbers * row_h - int(app_.u(14)));
  const Rect wave{x0, y, w, std::max(0, wave_h)};
  if (wave_h >= int(app_.u(20))) {
  c.fill(wave, th.panel);
  if (s) {
    if (kit_wave_ != s || kit_wave_w_ != wave.w) {
      kit_wave_ = s;
      kit_wave_w_ = wave.w;
      kit_peaks_.assign(size_t(wave.w), 0);
      for (int x = 0; x < wave.w; ++x) {
        const int a = int(int64_t(x) * s->frames / wave.w), e = std::max(a + 1, int(int64_t(x + 1) * s->frames / wave.w));
        float pk = 0;
        for (int j = a; j < e && j < s->frames; ++j) pk = std::max(pk, std::max(std::fabs(s->left(j)), std::fabs(s->right(j))));
        kit_peaks_[size_t(x)] = pk;
      }
    }
    const Color col = app_.track_colour(app_.track());
    const int mid = wave.y + wave.h / 2;
    for (int x = 0; x < wave.w; ++x) {
      const int h = int(kit_peaks_[size_t(x)] * (wave.h / 2 - 2));
      c.vline(wave.x + x, mid - h, mid + h + 1, col);
    }
  }
  c.stroke_rect(wave, 1, th.divider);
  y = wave.bottom() + int(app_.u(8));
  }

  for (const InspectorField& fl : fields) {
    if (!fl.adjust) continue;  // the numbers only; the actions are in the panel
    if (y + row_h > body.bottom()) break;
    const int rb = f.baseline_in(y, row_h);
    c.text(f, x0, rb, caps(fl.label).c_str(), th.text_secondary, sp);
    const std::string v = fl.value();
    c.text(fb, x0 + w - fb.measure(v.c_str()), rb, v.c_str(), th.text);
    y += row_h;
  }
  c.fill(Rect{kit_editor_grid_.right() + int(app_.u(2)), body.y + int(app_.u(10)), std::max(1, int(app_.u(1))),
              body.h - int(app_.u(20))},
         th.divider);
}

}  // namespace twill
