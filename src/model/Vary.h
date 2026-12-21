// Randomize, Ramp and Humanize for selected notes (design §7, "Randomize, Ramp and Humanize"): the
// rules, apart from any interface, so the piano roll's panel and the tests share them.
#pragma once
#include <cstdint>
#include <vector>

#include "model/Project.h"
#include "model/Scale.h"

namespace twill {

enum class VaryMode : uint8_t { Random, Ramp, Humanize };
enum class VaryTarget : uint8_t { Velocity, Probability, Timing, Lock, Pitch };
enum class VaryAnchor : uint8_t { Bar, Beat, None };

struct VaryParams {
  VaryMode mode = VaryMode::Random;
  VaryTarget target = VaryTarget::Velocity;
  ParamId lock = kParamNone;  // the setting, for VaryTarget::Lock
  // Random: how far a value may move either way, in the target's units (velocity steps,
  // probability percent, milliseconds, percent of a locked setting's range, or notes of the scale).
  float amount = 10;
  // Ramp: the first note's value and the last's, in the target's units (a locked setting's own
  // units; milliseconds of offset for timing; note numbers for pitch).
  float from = 0, to = 0;
  // Humanize: the most the timing drifts (ms), where it lands on the grid, and the velocity's
  // random spread (0: velocities left alone).
  float drift_ms = 10;
  VaryAnchor anchor = VaryAnchor::Bar;
  float velocity_amount = 6;
  // Pitch: the notes land on this key's scale (Chromatic: any note). A chord moves as one, by the
  // same number of the scale's notes; Ramp puts its lowest note on the line.
  int key = 0;
  ScaleType scale = ScaleType::Chromatic;
  uint32_t seed = 1;  // the same seed gives the same result
};

struct VaryContext {
  float tempo = 120;
  Tick beat = kTicksPerQuarter, bar = 4 * kTicksPerQuarter;
  Tick clip_length = 0;
  float lock_default = 0;  // the track's own value of the locked setting (for notes without the lock)
};

// The notes as they'd be: the same ids, in the same order as given. `full`: how many notes had no
// room for the lock (left unchanged).
std::vector<Note> vary_notes(const std::vector<Note>& notes, const VaryParams& p, const VaryContext& ctx, int* full = nullptr);

// A value of the target, as Ramp's From and To show it: the note's velocity, probability, its
// lock's value (or the track's), its pitch, or 0 for timing.
float vary_value(const Note& n, const VaryParams& p, const VaryContext& ctx);

// `note` moved by `steps` notes of the scale (a note outside it counts the scale's next note as the
// first step); -1 if that's outside 0 to 127.
int scale_step(int note, int steps, int key, ScaleType scale);

// Milliseconds at the tempo, in ticks.
Tick ms_to_ticks(float ms, float tempo);

}  // namespace twill
