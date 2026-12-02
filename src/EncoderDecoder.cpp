#include "EncoderDecoder.h"

EncoderDecoder::Events EncoderDecoder::update(uint32_t nowMs, bool a, bool b, bool buttonDown) {
  Events ev;
  const uint8_t ab = static_cast<uint8_t>((a ? 2 : 0) | (b ? 1 : 0));
  if (!started_) {
    started_ = true;
    ab_ = ab;
    rawDown_ = down_ = buttonDown;
    rawSinceMs_ = downSinceMs_ = nowMs;
    holdFired_ = buttonDown; // held at start-up: not a press
    return ev;
  }

  // Gray-code transition table: index = old AB << 2 | new AB.
  // +1 = 00->01->11->10->00, -1 the other way, 0 = no change or invalid.
  static const int8_t kTable[16] = {0, +1, -1, 0, -1, 0, 0, +1, +1, 0, 0, -1, 0, -1, +1, 0};
  if (ab != ab_) {
    sub_ += kTable[(ab_ << 2) | ab];
    ab_ = ab;
    // Steps are counted at the detent (both phases high with the
    // pull-ups). Rounding there means a missed or bounced transition costs
    // at most that one step and never shifts the following ones.
    if (ab == 3) {
      if (sub_ >= 2) ev.steps = 1;
      else if (sub_ <= -2) ev.steps = -1;
      sub_ = 0;
    } else if (sub_ > kTransitionsPerStep || sub_ < -kTransitionsPerStep) {
      sub_ = 0; // lost track (no detent seen): start over
    }
  }

  if (buttonDown != rawDown_) {
    rawDown_ = buttonDown;
    rawSinceMs_ = nowMs;
  }
  if (rawDown_ != down_ && nowMs - rawSinceMs_ >= kDebounceMs) {
    down_ = rawDown_;
    if (down_) {
      downSinceMs_ = rawSinceMs_;
      holdFired_ = false;
    } else if (!holdFired_) {
      const uint32_t held = rawSinceMs_ - downSinceMs_;
      if (held >= kLongPressMs) {
        ev.longPress = true;
      } else {
        ev.click = true;
      }
    }
  }
  if (down_ && !holdFired_ && nowMs - downSinceMs_ >= kHoldMs) {
    holdFired_ = true;
    ev.hold = true;
  }
  return ev;
}
