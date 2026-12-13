// What the slice editor and the sample editor share: the sample's rate, levels, zero crossings and
// the way times are written. The view itself (zoom, overview, waveform, ruler) is InstrumentView's,
// in WaveEditor.cpp.
#pragma once

#include <algorithm>
#include <cstdio>
#include <string>

#include "engine/Sample.h"

namespace twill {
namespace wave_edit {

constexpr int kRate = 48000;                 // samples are kept at 48 kHz
constexpr int kSnapReach = kRate / 1000;     // 1 ms: how far a point looks for a zero crossing
constexpr float kText = 13, kSmall = 11;

// A frame as a fraction of the sample that turns back into the same frame (int(frac * frames)).
inline float frac_of(int frame, int frames) { return (frame + 0.5f) / float(frames); }
inline int frame_of(float frac, int frames) { return std::max(0, std::min(frames, int(frac * frames))); }

// A frame's level, both channels together.
inline float level(const SampleData& s, int f) {
  f = std::max(0, std::min(s.frames - 1, f));
  return s.channels > 1 ? 0.5f * (s.at(f, 0) + s.at(f, 1)) : s.at(f, 0);
}

// The zero crossing nearest `target` within reach, between lo and hi: one past `old` in the
// direction moved (dir -1 or 1), or either side (dir 0). The target itself if there's none.
inline int snap_to_zero(const SampleData& s, int target, int old, int dir, int lo, int hi) {
  auto crossing = [&](int f) {
    if (f <= 0 || f >= s.frames) return false;
    const float a = level(s, f - 1), b = level(s, f);
    return b == 0 || (a < 0) != (b < 0);
  };
  auto allowed = [&](int f) { return f >= lo && f <= hi && (dir == 0 || (dir > 0 ? f > old : f < old)); };
  for (int d = 0; d <= kSnapReach; ++d)
    for (int f : {target - d, target + d})
      if (allowed(f) && crossing(f)) return f;
  return std::max(lo, std::min(hi, target));
}

inline std::string seconds_text(double secs, double step) {
  char b[32];
  if (step < 0.01) std::snprintf(b, sizeof b, "%.3f s", secs);
  else if (step < 0.1) std::snprintf(b, sizeof b, "%.2f s", secs);
  else std::snprintf(b, sizeof b, "%.1f s", secs);
  return b;
}

inline std::string length_text(double secs) {
  char b[32];
  if (secs < 1) std::snprintf(b, sizeof b, "%.0f ms", secs * 1000);
  else std::snprintf(b, sizeof b, "%.2f s", secs);
  return b;
}

}  // namespace wave_edit
}  // namespace twill
