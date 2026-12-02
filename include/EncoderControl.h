#pragma once

#include <stddef.h>
#include <stdint.h>

#include "EncoderDecoder.h"

// ---------------------------------------------------------------------------
// What the encoder does, by the running mode (agreed with the user
// 2026-12-02). Plain C++, host-tested; Encoder.cpp applies the outputs.
//
//   CW    rotate        CW speed, 1 WPM per step (5..99)
//         short press   rotation -> CW pitch (10 Hz steps, 300..1200);
//                       press again or 10 s idle returns to speed
//   RTTY  short press   menu: MARK -> SHIFT -> BAUD -> REV -> (off);
//                       10 s idle leaves the menu
//         rotate        MARK: 10 Hz steps, space follows (shift kept)
//                       SHIFT: 170/200/425/450/850 Hz
//                       BAUD: 45.45/50/75
//                       REV: on/off
//   both  hold 3 s      rotation -> audio level to the PC (2 % steps);
//                       short press or 10 s idle returns
//         release after 1..3 s
//                       on an edited item (pitch, menu item, PC level):
//                       reset it to its default; otherwise TFT theme
// ---------------------------------------------------------------------------

class EncoderControl {
 public:
  // Values match StatusDisplay::showEncoder().
  enum class Target : uint8_t {
    None = 0,
    Speed = 1,
    Pitch = 2,
    PcLevel = 3,
    Mark = 4,
    Shift = 5,
    Baud = 6,
    Rev = 7,
  };

  struct Values {
    bool cw = false;
    uint8_t speedWpm = 20;
    uint16_t pitchHz = 700;
    uint8_t pcLevelPct = 50;
    uint16_t markHz = 2125;
    uint16_t spaceHz = 2295;
    uint16_t baudX100 = 4545; // 4545 / 5000 / 7500
    bool rxReverse = false;
  };

  // Bits of Output::changed: which config fields to save.
  static constexpr uint8_t kSpeed = 1, kPitch = 2, kPcLevel = 4, kTones = 8, kBaud = 16,
                           kRev = 32;

  struct Output {
    Values values;        // the new values (unchanged ones copied)
    uint8_t changed = 0;  // kSpeed | kPitch | ...
    bool toggleTheme = false;
  };

  // Defaults restored by the 1..3 s press.
  static constexpr uint16_t kDefaultMarkHz = 2125;
  static constexpr uint16_t kDefaultShiftHz = 170;
  static constexpr uint16_t kDefaultBaudX100 = 4545;
  static constexpr uint16_t kDefaultPitchHz = 700;
  static constexpr uint8_t kDefaultPcLevelPct = 50;

  static constexpr uint32_t kTimeoutMs = 10000;
  static constexpr uint16_t kToneMinHz = 300, kToneMaxHz = 3000;

  Output handle(uint32_t nowMs, const EncoderDecoder::Events &ev, const Values &in);

  Target target() const { return target_; }

  // Short text of the edited value for the TFT (e.g. "MARK 2125 Hz");
  // empty for None/Speed.
  static void describe(Target target, const Values &v, char *out, size_t size);

 private:
  bool temporary() const { return target_ != Target::None && target_ != Target::Speed; }
  void change(Output &out, int8_t steps);
  void resetToDefault(Output &out);

  Target target_ = Target::None;
  uint32_t lastUseMs_ = 0;
};
