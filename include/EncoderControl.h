#pragma once

#include <stdint.h>

#include "EncoderDecoder.h"

// ---------------------------------------------------------------------------
// What the encoder does, by the running mode (agreed with the user
// 2026-12-02). Plain C++, host-tested; Encoder.cpp applies the outputs.
//
//   CW:   rotate      = CW speed, 1 WPM per step (5..99)
//         short press = toggle rotation to CW pitch, 10 Hz per step
//                       (300..1200); press again, or 10 s without
//                       touching the knob, returns to speed
//   RTTY: rotate / short press = nothing yet (fine tuning etc. later)
//   both: hold 3 s    = rotation sets the audio level to the PC sound
//                       card (MCP4017), 2 % per step (0..100); a short
//                       press or 10 s idle returns
//         release after 1..3 s = TFT theme dark <-> light
// ---------------------------------------------------------------------------

class EncoderControl {
 public:
  // Values match StatusDisplay::showEncoder().
  enum class Target : uint8_t { None = 0, Speed = 1, Pitch = 2, PcLevel = 3 };

  static constexpr uint8_t kMinWpm = 5;
  static constexpr uint8_t kMaxWpm = 99;
  static constexpr uint16_t kMinPitchHz = 300;
  static constexpr uint16_t kMaxPitchHz = 1200;
  static constexpr uint16_t kPitchStepHz = 10;
  static constexpr uint32_t kPitchTimeoutMs = 10000; // also for PcLevel
  static constexpr uint8_t kPcLevelStepPct = 2;

  struct Output {
    bool setSpeed = false;
    uint8_t speedWpm = 0;
    bool setPitch = false;
    uint16_t pitchHz = 0;
    bool toggleTheme = false;
    bool setPcLevel = false;
    uint8_t pcLevelPct = 0;
  };

  // `speedWpm` / `pitchHz`: the current values (including changes not
  // yet saved), so fast turning accumulates correctly.
  Output handle(uint32_t nowMs, const EncoderDecoder::Events &ev, bool cwMode, uint8_t speedWpm,
                uint16_t pitchHz, uint8_t pcLevelPct);

  // Active rotation target, for the display (None outside CW).
  Target target() const { return target_; }

 private:
  Target target_ = Target::None;
  uint32_t lastPitchUseMs_ = 0; // last use of a temporary target
};
