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
//   - Button (active LOW): debounced; a release before kLongPressMs is a
//     click, holding for kLongPressMs fires one long press immediately
//     (no click on that release).
// ---------------------------------------------------------------------------

class EncoderDecoder {
 public:
  static constexpr uint32_t kDebounceMs = 20;
  static constexpr uint32_t kLongPressMs = 1000;
  static constexpr int8_t kTransitionsPerStep = 4;

  struct Events {
    int8_t steps = 0;   // + clockwise, - counter-clockwise
    bool click = false;
    bool longPress = false;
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
  bool longFired_ = false;
};
