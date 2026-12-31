// Turns raw held-button state into presses, releases and key repeat. Shared by all platforms, so
// repeat timing and button chords behave the same everywhere.
#pragma once
#include <cstdint>

#include "platform/Platform.h"

namespace twill {

class InputTracker {
 public:
  void update(uint32_t held, uint64_t now_us);

  bool held(uint32_t buttons) const { return (held_ & buttons) == buttons; }
  bool any_held() const { return held_ != 0; }
  bool pressed(uint32_t b) const { return (pressed_ & b) != 0; }   // went down this frame
  bool released(uint32_t b) const { return (released_ & b) != 0; }
  // Pressed this frame, or auto-repeating while held (for the d-pad).
  bool pressed_or_repeat(uint32_t b) const { return ((pressed_ | repeat_) & b) != 0; }
  uint32_t held_mask() const { return held_; }
  // Analog sticks (InputState::stick): a step of -1 or +1 on an axis when it's pushed, then again
  // and again while it's held, faster the further it's pushed; 0 otherwise. Each stick moves one
  // way at a time: up / down or left / right, whichever it was pushed first.
  void update_sticks(const float* stick, uint64_t now_us);
  int stick_step(int axis) const { return stick_step_[axis]; }
  bool stick_held() const { return stick_dir_[0] || stick_dir_[1] || stick_dir_[2] || stick_dir_[3]; }
  // How far each axis is pushed now (-1 to 1, 0 in the dead zone), one way per stick as above.
  float stick(int axis) const { return stick_val_[axis]; }
  // How far each axis is pushed, both ways at once (motion recording reads where the stick is).
  float stick_raw(int axis) const { return stick_raw_[axis]; }
  uint32_t raw() const { return raw_; }  // every button down, chords and all
  // Every button down now did its job elsewhere (a plugin's screen had them): none is pressed this
  // frame, and letting one go is no release. Select and Menu stay held, as chords have them.
  void consume_all() {
    chorded_ |= raw_ & ~kModifiers;
    pressed_ = released_ = repeat_ = 0;
  }
  // The buttons held now did their job (closing a panel, say): they aren't held for the views, and
  // letting them go isn't a release, until they're up again. (B closes a panel on its press; its
  // release would otherwise reach the arrangement and delete the clip under the cursor.)
  void consume_held() {
    if (raw_ & kModifiers) return;  // a chord's buttons are its own already
    chorded_ |= raw_;
    held_ = pressed_ = released_ = repeat_ = 0;
  }

 private:
  static constexpr uint32_t kRepeatable = kUp | kDown | kLeft | kRight;
  static constexpr uint64_t kRepeatDelayUs = 280000;
  static constexpr uint64_t kRepeatIntervalUs = 55000;

  // A button pressed while Select or Menu is held belongs to that chord until it's let go: once
  // the modifier is up, it isn't held for the views, and letting it go isn't a release. (Undo is
  // Select + B; B released after Select would otherwise reach the arrangement as a plain B and
  // delete the clip the undo had just brought back.)
  static constexpr uint32_t kModifiers = kSelect | kMenu;
  uint32_t held_ = 0, pressed_ = 0, released_ = 0, repeat_ = 0;
  uint32_t raw_ = 0, chorded_ = 0;
  uint64_t next_repeat_[kNumButtons] = {};
  int stick_dir_[4] = {}, stick_step_[4] = {};
  float stick_val_[4] = {}, stick_raw_[4] = {};
  uint64_t stick_next_[4] = {};
  int stick_axis_[2] = {-1, -1};  // per stick: -1 centred, 0 left / right, 1 up / down
};

}  // namespace twill
