#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// Rotary encoder + push button decoding, from sampled pin levels. Plain C++
// (no Arduino), so it runs in host unit tests; Encoder.cpp feeds it from the
// MCP23017 inputs.
//
//   - Rotation: full-quadrature state machine; invalid jumps (missed sample,
//     contact bounce) are ignored. One step per detent (encoders with one
//     full quadrature cycle per detent, resting with A=B=HIGH), counted
//     when the detent is reached.
//   - Button (active LOW), debounced, by how long it is held:
//       released before 1 s      -> click
//       released after 1..3 s    -> longPress (on release)
//       held for 3 s             -> hold, fired at once while still held;
//                                   nothing more on that release
//     (agreed with the user 2026-12-02: AF gain needs at least 3 s).
// ---------------------------------------------------------------------------

class EncoderDecoder {
 public:
  static constexpr uint32_t kDebounceMs = 20;
  static constexpr uint32_t kLongPressMs = 1000;
  static constexpr uint32_t kHoldMs = 3000;
  static constexpr int8_t kTransitionsPerStep = 4;

  struct Events {
    int8_t steps = 0;   // + clockwise, - counter-clockwise
    bool click = false;
    bool longPress = false; // released after 1..3 s
    bool hold = false;      // reached 3 s
  };

  // a, b: encoder phase levels; buttonDown: true while pressed.
  Events update(uint32_t nowMs, bool a, bool b, bool buttonDown);

 private:
  bool started_ = false;
  uint8_t ab_ = 0;
  int8_t sub_ = 0; // transitions since the last detent

  bool rawDown_ = false;
  uint32_t rawSinceMs_ = 0;
  bool down_ = false;
  uint32_t downSinceMs_ = 0;
  bool holdFired_ = false;
};
