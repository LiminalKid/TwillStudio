#include "app/InputTracker.h"

namespace twill {

const char* button_name(Button b) {
  switch (b) {
    case kUp: return "Up";
    case kDown: return "Down";
    case kLeft: return "Left";
    case kRight: return "Right";
    case kA: return "A";
    case kB: return "B";
    case kX: return "X";
    case kY: return "Y";
    case kL: return "L";
    case kR: return "R";
    case kL2: return "L2";
    case kR2: return "R2";
    case kStart: return "Start";
    case kSelect: return "Select";
    case kMenu: return "Menu";
    case kR3: return "R3";
  }
  return "?";
}

void InputTracker::update(uint32_t raw, uint64_t now) {
  if (raw & kModifiers) chorded_ |= raw & ~raw_ & ~kModifiers;
  const uint32_t held = (raw & kModifiers) ? raw : raw & ~chorded_;
  pressed_ = held & ~held_;
  released_ = held_ & ~held & ~chorded_;
  chorded_ &= raw;
  raw_ = raw;
  held_ = held;
  repeat_ = 0;
  for (int i = 0; i < kNumButtons; ++i) {
    uint32_t bit = 1u << i;
    if (!(bit & kRepeatable)) continue;
    if (pressed_ & bit) {
      next_repeat_[i] = now + kRepeatDelayUs;
    } else if ((held_ & bit) && now >= next_repeat_[i]) {
      repeat_ |= bit;
      next_repeat_[i] = now + kRepeatIntervalUs;
    }
  }
}

void InputTracker::update_sticks(const float* in, uint64_t now) {
  // Each stick goes the way it's first pushed (up / down or left / right) and ignores the other way
  // until it's back in the middle, so a push for one thing doesn't also do the other.
  float stick[4] = {in[0], in[1], in[2], in[3]};
  for (int i = 0; i < 4; ++i) stick_raw_[i] = in[i];
  for (int k = 0; k < 2; ++k) {
    float& x = stick[2 * k];
    float& y = stick[2 * k + 1];
    if (x == 0 && y == 0) stick_axis_[k] = -1;
    else if (stick_axis_[k] < 0) stick_axis_[k] = (x < 0 ? -x : x) >= (y < 0 ? -y : y) ? 0 : 1;
    if (stick_axis_[k] == 0) y = 0;
    else if (stick_axis_[k] == 1) x = 0;
  }
  for (int i = 0; i < 4; ++i) {
    const float v = stick[i];
    stick_val_[i] = v;
    const int dir = v > 0 ? 1 : v < 0 ? -1 : 0;
    stick_step_[i] = 0;
    // From one step every 300 ms just past the dead zone to one every 40 ms pushed all the way.
    const float a = v < 0 ? -v : v;
    const uint64_t interval = uint64_t(300000.0f - 260000.0f * (a > 1 ? 1.0f : a));
    if (dir != stick_dir_[i]) {
      stick_dir_[i] = dir;
      if (dir) {
        stick_step_[i] = dir;
        stick_next_[i] = now + interval + 150000;  // a pause after the first, as the d-pad has
      }
    } else if (dir && now >= stick_next_[i]) {
      stick_step_[i] = dir;
      stick_next_[i] = now + interval;
    }
  }
}

}  // namespace twill
