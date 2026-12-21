#include "model/Vary.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace twill {

namespace {

// A small, repeatable generator (splitmix64): the same seed rolls the same values everywhere.
struct Rng {
  uint64_t s;
  explicit Rng(uint32_t seed) : s(uint64_t(seed) * 0x9E3779B97F4A7C15ull + 0x2545F4914F6CDD1Dull) {}
  uint64_t next() {
    uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  float uniform() { return float(next() >> 40) / float(1ull << 24) * 2.0f - 1.0f; }  // -1 to 1
};

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

// Moves a note in time by `by`, keeping it inside the clip.
void shift(Note& n, Tick by, Tick clip_length) {
  Tick s = n.start + by;
  if (clip_length > 0) s = std::min(s, clip_length - n.length);
  n.start = std::max<Tick>(0, s);
}

bool set_value(Note& n, const VaryParams& p, const VaryContext& ctx, float v) {
  switch (p.target) {
    case VaryTarget::Velocity: n.velocity = uint8_t(clampf(std::round(v), 1, 127)); return true;
    case VaryTarget::Probability: n.probability = uint8_t(clampf(std::round(v), 0, 100)); return true;
    case VaryTarget::Timing:
    case VaryTarget::Pitch: return true;  // moved by the caller
    case VaryTarget::Lock: {
      const ParamInfo* info = param_info(p.lock);
      if (info) {
        v = clampf(v, info->min, info->max);
        if (info->integer) v = std::round(v);
      }
      (void)ctx;
      return n.set_lock(p.lock, v);
    }
  }
  return true;
}

// Moves the notes at `idx` (one moment's) by `steps` of the scale, fewer if a note would leave 0 to 127.
void step_pitches(std::vector<Note>& out, const std::vector<size_t>& idx, int steps, const VaryParams& p) {
  for (int r = steps; r != 0; r += r > 0 ? -1 : 1) {
    bool ok = true;
    for (size_t i : idx) ok &= scale_step(out[i].pitch, r, p.key, p.scale) >= 0;
    if (!ok) continue;
    for (size_t i : idx) out[i].pitch = uint8_t(scale_step(out[i].pitch, r, p.key, p.scale));
    return;
  }
}

// The number of the scale's notes at or below `note` (0 to 127), less one.
int degree_below(int note, int key, ScaleType scale) {
  int d = -1;
  for (int n = 0; n <= note && n < 128; ++n) d += in_scale(n, key, scale) ? 1 : 0;
  return d;
}

float lock_range(ParamId id) {
  const ParamInfo* info = param_info(id);
  return info ? info->max - info->min : 1.0f;
}

}  // namespace

int scale_step(int note, int steps, int key, ScaleType scale) {
  if (steps == 0) return note;
  const int db = degree_below(note, key, scale);
  const int target = steps > 0 || in_scale(note, key, scale) ? db + steps : db + 1 + steps;
  if (target < 0) return -1;
  int d = -1;
  for (int n = 0; n < 128; ++n)
    if (in_scale(n, key, scale) && ++d == target) return n;
  return -1;
}

Tick ms_to_ticks(float ms, float tempo) {
  return Tick(std::lround(double(ms) / 1000.0 * double(tempo) / 60.0 * double(kTicksPerQuarter)));
}

float vary_value(const Note& n, const VaryParams& p, const VaryContext& ctx) {
  switch (p.target) {
    case VaryTarget::Velocity: return n.velocity;
    case VaryTarget::Probability: return n.probability;
    case VaryTarget::Timing: return 0;
    case VaryTarget::Pitch: return n.pitch;
    case VaryTarget::Lock: {
      const ParamLock* lk = n.lock(p.lock);
      return lk ? lk->value : ctx.lock_default;
    }
  }
  return 0;
}

std::vector<Note> vary_notes(const std::vector<Note>& notes, const VaryParams& p, const VaryContext& ctx, int* full) {
  std::vector<Note> out = notes;
  if (full) *full = 0;
  if (out.empty()) return out;
  Rng rng(p.seed);
  // The moments the notes start, in order: notes that start together (a chord) are one.
  std::map<Tick, int> moments;
  for (const Note& n : notes) moments.emplace(n.start, 0);
  {
    int i = 0;
    for (auto& m : moments) m.second = i++;
  }
  const Tick first = moments.begin()->first, last = moments.rbegin()->first;

  if (p.target == VaryTarget::Pitch && p.mode != VaryMode::Humanize) {
    std::vector<std::vector<size_t>> at(moments.size());
    for (size_t i = 0; i < notes.size(); ++i) at[size_t(moments[notes[i].start])].push_back(i);
    for (const auto& m : moments) {
      const std::vector<size_t>& idx = at[size_t(m.second)];
      if (p.mode == VaryMode::Random) {
        step_pitches(out, idx, int(std::lround(rng.uniform() * p.amount)), p);
        continue;
      }
      // Ramp: the chord's lowest note to the scale's note nearest the line (the lower one of two).
      int low = 127;
      for (size_t i : idx) low = std::min<int>(low, notes[i].pitch);
      const float t = last > first ? float(m.first - first) / float(last - first) : 0.0f;
      const int want = int(std::lround(clampf(p.from + (p.to - p.from) * t, 0, 127)));
      int target = -1;
      for (int d = 0; d < 128 && target < 0; ++d)
        for (int c : {want - d, want + d})
          if (target < 0 && c >= 0 && c < 128 && in_scale(c, p.key, p.scale)) target = c;
      if (target < 0 || target == low) continue;
      const int dt = degree_below(target, p.key, p.scale), dl = degree_below(low, p.key, p.scale);
      const int steps = in_scale(low, p.key, p.scale) || target < low ? dt - dl - (in_scale(low, p.key, p.scale) ? 0 : 1) : dt - dl;
      step_pitches(out, idx, steps, p);
    }
    return out;
  }

  if (p.mode == VaryMode::Random) {
    if (p.target == VaryTarget::Timing) {
      // Plain jitter: each moment on its own.
      std::vector<Tick> by(moments.size());
      for (Tick& b : by) b = ms_to_ticks(rng.uniform() * p.amount, ctx.tempo);
      for (size_t i = 0; i < out.size(); ++i) shift(out[i], by[size_t(moments[notes[i].start])], ctx.clip_length);
      return out;
    }
    const float span = p.target == VaryTarget::Lock ? lock_range(p.lock) * p.amount / 100.0f : p.amount;
    for (Note& n : out)
      if (!set_value(n, p, ctx, vary_value(n, p, ctx) + rng.uniform() * span) && full) ++*full;
    return out;
  }

  if (p.mode == VaryMode::Ramp) {
    for (Note& n : out) {
      // In proportion to where the note is in time, not its place in the order.
      const float t = last > first ? float(n.start - first) / float(last - first) : 0.0f;
      const float v = p.from + (p.to - p.from) * t;
      if (p.target == VaryTarget::Timing) shift(n, ms_to_ticks(v, ctx.tempo), ctx.clip_length);
      else if (!set_value(n, p, ctx, v) && full) ++*full;
    }
    return out;
  }

  // Humanize. The timing drifts: each moment's drift is the last one's plus a small random step,
  // kept within the amount, so neighbours move together; then it's scaled down towards the anchors
  // (zero on one, largest halfway between two).
  const float most = std::max(0.0f, p.drift_ms);
  const Tick span = p.anchor == VaryAnchor::Bar ? ctx.bar : p.anchor == VaryAnchor::Beat ? ctx.beat : 0;
  std::vector<Tick> by(moments.size());
  float drift = 0;
  for (const auto& m : moments) {
    drift = clampf(drift + rng.uniform() * most / 3.0f, -most, most);
    float scale = 1;
    if (span > 0) scale = float(std::sin(3.14159265358979 * double(m.first % span) / double(span)));
    by[size_t(m.second)] = ms_to_ticks(drift * scale, ctx.tempo);
  }
  for (size_t i = 0; i < out.size(); ++i) {
    shift(out[i], by[size_t(moments[notes[i].start])], ctx.clip_length);
    if (p.velocity_amount > 0)
      out[i].velocity = uint8_t(clampf(std::round(out[i].velocity + rng.uniform() * p.velocity_amount), 1, 127));
  }
  return out;
}

}  // namespace twill
