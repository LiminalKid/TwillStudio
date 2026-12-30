// The sound of the current track (design §7, "Instrument"): a list of settings on the left, and a
// picture on the right (the engine for the macro oscillator; the waveform, the kit's slots or a
// multisample's zones for the sampler; the envelope while its settings are chosen). Also the
// sample browser.
//
//   Up/Down        choose a setting           Left/Right   change it (R held: bigger steps)
//   A              on a sample: browse; on an action: do it
//   B              reset the setting to its default
//   Y              play the sound
//   L/R            previous / next track
//
// Browser: Up/Down choose, A open folder or pick, B up a folder (or close), Y preview, X close.
//
// Recorder (design §6, "Recording samples"): the Record row under Sample (or Slot sample) opens it
// in place of the settings. Ready: Up/Down choose, Left/Right change, A record (or listen for the
// first sound), B or X close. Listening: A record now, B cancel. Recording: A stop, B cancel.
// Keep?: A keep, Y play, B record again, X discard.
//
// The pointer (App.h, "The pointer"), where there is one: the settings work as a panel's rows do (a
// press selects one; a press on the selected one does its job, or a click steps its value, Shift
// the other way; a drag across changes it); a press or drag on a setting's bar sets it there; a
// right-click or a double click resets it (B). A press on the picture plays the sound (Y), on a
// kit's pad selects that pad and plays it. In the browser a press selects (an audio file is heard
// as well) and a press on the selection opens or picks it; a press on the folder's name goes up;
// a right-click or a long press closes it. The wheel, a drag up and down and two fingers go
// through the list.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app/App.h"
#include "app/Recorder.h"

namespace twill {

// Text wrapped into lines no wider than `w` (InstrumentView.cpp).
std::vector<std::string> wrap(const Font& f, const std::string& text, float w);

class InstrumentView {
 public:
  explicit InstrumentView(App& app) : app_(app) {}

  void handle_input();
  void tick();  // the zone map follows the zones sounding
  void draw(Canvas& c);
  std::vector<Hint> hints() const;
#if TWILL_PLUGINS
  bool browsing() const { return browser_open_ || plugins_open_; }
#else
  bool browsing() const { return browser_open_; }
#endif

  // A global chord used L or R (L/R + Start): releasing it then does nothing here.

  void pointer(const Gesture& g);
  // Where things are on screen, for the pointer's tests (empty when not shown).
  Rect row_rect(int row);
  Rect value_bar_rect(int row);
  Rect entry_rect(int entry) const;  // the browser's (or the plugin list's)
  Rect picture_rect() const;
  Rect kit_pad_rect(int slot) const;
  int selection() const { return sel_; }
  int browser_selection() const { return bsel_; }
  // At the last draw of the Sound page: an explanation that needed more than kHelpLines, or "".
  const std::string& help_overflow() const { return help_overflow_; }
  int kit_slot() const { return kit_slot_; }
  enum Mark { kMarkStart, kMarkLoopStart, kMarkLoopEnd, kMarkEnd };  // the sample editor's points
  bool slices_open() const { return slices_open_; }
  int slice_plays() const { return slice_plays_; }
  const std::vector<int>& slices_sounding() const { return slice_sounding_; }  // lit in the editor  // how many times a slice has been played
  bool sample_editor_open() const { return sample_open_; }
  bool editor_open() const { return slices_open_ || sample_open_ || kit_open_; }  // full screen: no Sel+X hint
  bool kit_open() const { return kit_open_; }
  int kit_pad() const { return kit_slot_; }  // the pad chosen in the kit editor (and played by Y on the Sound page)
  // Select + Y / Select + R in the kit editor: copy the chosen pad, or paste onto it. Else nothing.
  void kit_copy_paste(bool copy);
  Rect tuner_rect() const { return tuner_; }
  int chosen_mark() const { return mark_sel_; }
  int slice_selection() const { return slice_sel_; }
  Rect edit_wave_rect() const { return edit_wave_; }  // the editor's waveform, as last drawn
  int find_row(const char* label);  // -1 if there's none

  // The sample recorder.
  bool recorder_open() const { return recorder_open_; }
  Recorder* recorder() { return recorder_.get(); }
  bool recorder_warning() const { return rec_warning_; }
  void leave();  // the view is left: the recorder closes

 private:
  struct Row {
    std::string label;
    std::function<std::string()> value;
    std::function<float()> fraction;            // for the bar; negative: no bar
    std::function<void(int step, bool coarse)> adjust;
    std::function<void()> press;                // A; null if A does nothing here
    std::function<void()> reset;                // B; null if nothing to reset
    ParamId param = kParamNone;                 // the setting it changes, if it's one
    bool dim = false;                           // shown, but not to be changed now
    bool rule_after = false;                    // a rule under it, ending a group of rows
    bool opens = false;                         // A opens another screen: "..." after the name
  };
  std::vector<Row> rows();
  int draw_help(Canvas& c, const Rect& r, const std::string& text, const std::vector<std::string>& all);
  static constexpr int kHelpLines = 4;  // the most an explanation may take
  std::string help_overflow_;  // the first explanation that needed more lines, if any
  std::vector<Row> current_rows() { return recorder_open_ ? recorder_rows() : rows(); }
  Row param_row(ParamId id, const char* label = nullptr);
  void slice_rows(std::vector<Row>& out, const std::function<void(const std::function<void(Track&)>&)>& change);
  enum class Browse { Samples, Presets };  // what the file browser lists besides folders
  void open_browser(std::function<void(const std::string&)> on_pick, const std::string& start,
                    Browse what = Browse::Samples);
  void browser_input();
  void close_browser();
  void browser_go(const std::string& dir, const std::string& select);
  void browser_up();  // to the parent, with the folder it came from selected
  void browser_choose(int entry, bool preview);  // A (or, preview: Y) on an entry
  // The pointer.
  Rect list_rect() const;
  Rect bar_in(const Rect& row) const;  // a row's value bar
  int row_at(int count, int x, int y) const;
  int entry_at(int x, int y) const;
  void pointer_list(const Gesture& g);
  void pointer_browser(const Gesture& g);
  void step_selection(int dir);
  void set_from_bar(const Row& row, const Rect& bar, int x);
  void draw_browser(Canvas& c, const Rect& r);
  void draw_waveform(Canvas& c, const Rect& r, const SampleData& s, const Track& t);
  // The sampler's heading, as the synth's engines have theirs: the mode small, SAMPLER large. Returns
  // the y below it.
  int draw_sampler_heading(Canvas& c, const Rect& r, const Track& t);
  void draw_kit(Canvas& c, const Rect& r, const Track& t);
  // The sixteen pads in `r`, pad 1 at the bottom left; `chosen` bracketed; `big`: the kit editor's.
  void draw_pads(Canvas& c, const Rect& r, const Track& t, int chosen, bool big);
  Rect pad_cell(const Rect& grid, int i) const;
  Rect kit_grid_;  // where the Sound page last drew its pads
  void draw_macro(Canvas& c, const Rect& r, const Track& t);
  void draw_zones(Canvas& c, const Rect& r, const Track& t);
  // While the amp envelope's settings are chosen: its shape, the selected stage marked.
  void draw_adsr(Canvas& c, const Rect& r, const Track& t, ParamId selected);
  void draw_filter(Canvas& c, const Rect& r, const Track& t, ParamId selected);
  void draw_lpg(Canvas& c, const Rect& r, const Track& t, ParamId selected);
  int audition_note() const;

  // The recorder: opened for the track's sample or a kit slot (-1: the sample).
  void open_recorder(int slot);
  void close_recorder();
  bool reopen_input();  // the chosen input, again (after a change of input)
  std::vector<Row> recorder_rows();
  void recorder_input();
  void recorder_go();     // A in Ready, Listening and Recording
  void recorder_keep();   // A in Keep?: saved, and into the track
  void recorder_play();   // Y in Keep?
  void draw_recorder(Canvas& c, const Rect& pic);
  std::string take_name() const;  // "<track> rec <n>", the first n not used
  std::string chosen_input() const;  // the input to open: the one set, if it's there; else the default
  bool input_is_mic() const;
  bool recorder_open_ = false;
  std::unique_ptr<Recorder> recorder_;
  int rec_track_ = -1, rec_slot_ = -1;
  int saved_sel_ = 0, saved_top_ = 0;
  bool rec_warning_ = false, rec_warned_ = false;  // the speakers card: up now; shown already
  Recorder::State rec_drawn_ = Recorder::State::Closed;
  std::string rec_error_;
  std::shared_ptr<const SampleData> rec_preview_;
  std::vector<float> rec_bins_;  // the take's peaks, 10 ms each, for drawing as it grows

  // The pointer: what the press found, and what a drag does.
  bool press_was_selected_ = false, press_acted_ = false, tap_acted_ = false, pointer_group_ = false;
  enum class Slide { Off, None, Adjust, Value, Scroll } slide_ = Slide::Off;
  int slide_row_ = -1;
  float slide_acc_ = 0, wheel_acc_ = 0;

  App& app_;
  int sel_ = 0, top_ = 0;
  int kit_slot_ = 0;
  int slice_sel_ = 0;  // the Slicer's slice chosen in the slice editor (Y on the Sound page plays it, by hand)

  // The slice editor (Edit slices, SliceEditor.cpp): the Slicer's sample across the whole screen,
  // zoomed in or out, to place slices by hand.
  void open_slices();
  void close_slices();
  void slices_input();
  void draw_slices(Canvas& c, const Rect& r);
  void pointer_slices(const Gesture& g);
  void slices_panel();  // X: the slice's panel
  std::vector<Hint> slices_hints() const;
  void slices_tick();
  void change_track(const std::function<void(Track&)>& f);  // the shown track, as an undo step
  void step_slice_mode(int step);  // Equal, At transients, By hand (from the slices as they are)
  std::vector<int> slice_frames() const;  // each slice's first frame, then the last one's end
  std::vector<float> cuts_by_hand() const;  // the cuts as they are, by hand or not
  // Slice i's start to about `frame`, snapped to a zero crossing (beyond its old place in the
  // direction it moved: dir -1 or 1; 0 for either side). Slice 1's start is Start.
  void set_slice_start(int i, int frame, int dir, bool exact = false);  // exact: no snapping
  void split_slice(int i, int at_frame);  // at_frame -1: at its strongest hit, or its middle
  void join_slice(int i);                 // to the one before
  void play_slice(int i);
  void show_slice(int i);                 // scrolled into view
  bool slices_open_ = false;
  bool slice_moving_ = false;             // A held and Left/Right used: a move, one undo step
  bool slice_a_down_ = false;             // A went down in the editor (the A that opened it doesn't split)
  uint64_t slice_play_us_ = 0;
  int slice_plays_ = 0;
  int slice_play_from_ = 0, slice_play_to_ = 0;
  int drag_slice_ = -1;                   // the pointer is moving this slice's start (-2: panning)

  // The kit editor (Edit kit, KitEditor.cpp): a kit's sixteen pads across the screen, pad 1 at the
  // bottom left. The d-pad chooses a pad, Y plays it, A chooses its sample, X opens its settings,
  // B goes back; Select + Y copies a pad and Select + R pastes it.
  void open_kit_editor(int pad);  // -1: on the pad chosen last
  void close_kit_editor();
  void kit_input();
  void kit_tick();
  void kit_panel();
  std::vector<Hint> kit_hints() const;
  void draw_kit_editor(Canvas& c, const Rect& r);
  void pointer_kit(const Gesture& g);
  void play_pad(int i);
  void choose_pad_sample(int i);
  // `path` into pad i, and the samples after it in its folder (by name) into the pads after i.
  void fill_pads(int i, const std::string& path);
  std::vector<InspectorField> pad_fields(int i);  // the pad's settings, as its panel lists them
  bool kit_open_ = false;
  Rect kit_editor_grid_;
  bool kit_clip_full_ = false;  // a pad copied (Select + Y)
  KitSlot kit_clip_;
  std::shared_ptr<const SampleData> kit_wave_;  // the chosen pad's sample, and its peaks
  int kit_wave_w_ = 0;
  std::vector<float> kit_peaks_;

  // The sample editor (Edit sample, SampleEditor.cpp): a Sampler's sample across the whole screen,
  // to set Start, End and the loop, find a loop, and make an edited copy (normalized, cropped,
  // faded). Left/Right choose a point, A held + Left/Right moves it, Up/Down zoom, Y plays (and
  // keeps playing the loop), X opens the panel, B goes back. A loop point chosen shows the loop
  // tuner: the end of the loop against its start.
  void open_sample_editor();
  void close_sample_editor();
  void sample_input();
  void draw_sample_editor(Canvas& c, const Rect& r);
  void draw_loop_tuner(Canvas& c, const Rect& r, int la, int lb);
  void pointer_sample(const Gesture& g);
  void sample_panel();
  std::vector<Hint> sample_hints() const;
  void sample_tick();
  std::vector<int> marks_shown() const;    // the points Left/Right go through, in order
  int mark_frame(int mark) const;
  // Snapped to a zero crossing (unless exact), kept in order.
  void set_mark(int mark, int frame, int dir, bool exact = false);
  void start_preview();                    // the sample played (held: a loop keeps going)
  void stop_preview();
  void find_loop();                        // the next of the loops found, set, and played
  // An edited copy of the sample, written as a new file and put in the track (one undo step).
  // `edit` changes the frames (interleaved, the sample's channels) and Start, End and the loop.
  void edit_copy(const char* what, const std::function<bool(std::vector<float>& data, int channels, SamplerSettings& sm)>& edit);
  bool sample_open_ = false;
  int mark_sel_ = kMarkStart;
  bool mark_moving_ = false, mark_a_down_ = false;
  int drag_mark_ = -1;                     // the pointer is moving this point (-2: panning)
  int preview_pitch_ = -1;                 // the note held for the preview (-1: none)
  uint64_t preview_us_ = 0;
  std::vector<std::pair<int, int>> loops_found_;  // loop start and end, best first
  const SampleData* loops_for_ = nullptr;
  int loops_from_ = -1, loops_to_ = -1, loop_next_ = 0;
  int fade_in_ms_ = 10, fade_out_ms_ = 50;
  int saved_sample_sel_ = 0;
  Rect tuner_;

  // The waveform view both editors share (WaveEditor.cpp).
  void zoom_edit(float factor, int anchor_x);  // around the frame under anchor_x (-1: the editor's focus)
  void clamp_edit_view();                 // the view kept on the sample
  void show_frames(double a, double b);   // `a` in view (and up to `b`, if that fits)
  void edit_view_reset();                 // zoomed all the way out
  double edit_focus_frame() const;        // the chosen slice's start, or the chosen point
  int frame_at_x(int x) const;
  int x_of_frame(double frame) const;
  void draw_edit_heading(Canvas& c, const Rect& r, const char* title, const std::string& info);
  void layout_edit(const Rect& r, int below);  // the overview and the waveform, `below` left under the ruler
  void draw_edit_overview(Canvas& c, int in_a, int in_b, const std::vector<int>& marks);
  void draw_edit_wave(Canvas& c, int in_a, int in_b, Color col);  // frames in_a..in_b in `col`
  void draw_edit_ruler(Canvas& c);
  bool pointer_edit_view(const Gesture& g);  // the wheel, a pinch, a tap on the overview
  void pan_edit(int dx);
  std::shared_ptr<const SampleData> edit_sample_;
  double view_frame_ = 0, view_fpp_ = 1;  // the zoomed view: its first frame, frames per pixel
  bool edit_fit_ = false;                 // zoom all the way out once the waveform's width is known
  Rect edit_wave_, edit_overview_;        // where they were drawn, for the pointer
  std::vector<float> overview_peaks_;     // the whole sample, a peak per pixel of the strip
  int saved_slices_sel_ = 0;
  std::vector<int> slice_sounding_;  // the slice editor: the slices sounding, as last drawn
  Rect slice_tabs_rect_;              // and the row they're lit in, redrawn when they change
  std::vector<int> sounding_;  // the zones of this track's multisample sounding, as last drawn

  // Browser.
  bool browser_open_ = false;
  Browse browse_ = Browse::Samples;
  std::string dir_;                      // absolute, ends with '/'
  std::vector<Platform::DirEntry> entries_;  // starts with ".." ("Up a folder") below the root
  bool list_browser_dir(const std::string& dir, const std::string& select);  // false: unreadable
  // The folder a file was last chosen from (samples and presets each have their own; kept in the
  // settings): absolute, or empty. Listed first as "Last folder: ..." wherever the browser is
  // somewhere else, and selected when the browser opens, so it's one press back there.
  std::string last_browse_dir() const;
  static constexpr const char* kLastFolderEntry = "\x01last";  // its entry's name
  int bsel_ = 0, btop_ = 0;
  std::function<void(const std::string&)> on_pick_;
  std::shared_ptr<const SampleData> preview_;

#if TWILL_PLUGINS
  // The plugin list (a Plugin track's "Plugin" row): what the platform has installed.
  // Up/Down choose (R held: by 10), A picks, B or X close.
  bool plugins_open_ = false;
  std::vector<PluginInfo> plugin_list_;
  int psel_ = 0, ptop_ = 0;
  void open_plugins();
  void plugins_input();
  void draw_plugins(Canvas& c, const Rect& r);
  void draw_plugin(Canvas& c, const Rect& r, const Track& t);
#endif

  // Waveform overview cache.
  const SampleData* wave_for_ = nullptr;
  std::shared_ptr<const SampleData> wave_hold_;  // the one shown, kept so its address stays its own
  int wave_width_ = 0;
  std::vector<float> wave_peaks_;  // per column: max |l|,|r|
};

}  // namespace twill
