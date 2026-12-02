#pragma once

#include <stddef.h>
#include <stdint.h>

#include "EncoderDecoder.h"

// ---------------------------------------------------------------------------
// What the encoder does, by the running mode (agreed with the user
// 2026-12-02). Plain C++, host-tested; Encoder.cpp applies the outputs.
//
// Live values (applied and saved as you turn, no confirmation):
//   CW speed (turning in CW), PC audio level (after a 3 s hold).
//
// Edited values (applied at once as a preview, saved only on a short
// press; 10 s without touching the knob reverts them):
//   CW    short press  -> edit PITCH (10 Hz steps)
//         short press  -> confirm + save, back to speed
//   RTTY  short press  -> menu; turning selects MARK / SHIFT / BAUD /
//                         REV / AFC / EXIT
//         short press  -> edit the selected item; turning changes it
//                         (MARK 10 Hz with space following, SHIFT
//                         170/200/425/450/850, BAUD 45.45/50/75, REV,
//                         AFC on/off)
//         short press  -> confirm + save, back to the item list
//         short press on EXIT, or 10 s idle -> leave the menu
//   both  release after 1..3 s: while editing, set the default value
//         (still to be confirmed); otherwise toggle the TFT theme
//         hold 3 s: PC audio level (live); a short press or 10 s idle
//         returns; 1..3 s press there resets it to 50 %
// ---------------------------------------------------------------------------

class EncoderControl {
 public:
  // Values match StatusDisplay::showEncoder().
  enum class Target : uint8_t {
    None = 0,
    Speed = 1,
    Pitch = 2,   // editing
    PcLevel = 3,
    Mark = 4,    // editing (RTTY)
    Shift = 5,
    Baud = 6,
    Rev = 7,
    Menu = 8,    // RTTY item list
    Afc = 9,     // editing (RTTY)
  };

  // Items of the RTTY menu list, in order.
  enum class Item : uint8_t { Mark, Shift, Baud, Rev, Afc, Exit };
  static constexpr uint8_t kItemCount = 6;

  struct Values {
    bool cw = false;
    uint8_t speedWpm = 20;
    uint16_t pitchHz = 700;
    uint8_t pcLevelPct = 50;
    uint16_t markHz = 2125;
    uint16_t spaceHz = 2295;
    uint16_t baudX100 = 4545; // 4545 / 5000 / 7500
    bool rxReverse = false;
    bool afc = false;
  };

  // Field bits for Output masks.
  static constexpr uint8_t kSpeed = 1, kPitch = 2, kPcLevel = 4, kTones = 8, kBaud = 16,
                           kRev = 32, kAfc = 64;

  struct Output {
    Values values;        // the new values (unchanged ones copied)
    uint8_t preview = 0;  // apply these fields now, without saving
    uint8_t save = 0;     // apply and save these fields
    bool toggleTheme = false;
  };

  static constexpr uint16_t kDefaultMarkHz = 2125;
  static constexpr uint16_t kDefaultShiftHz = 170;
  static constexpr uint16_t kDefaultBaudX100 = 4545;
  static constexpr uint16_t kDefaultPitchHz = 700;
  static constexpr uint8_t kDefaultPcLevelPct = 50;

  static constexpr uint32_t kTimeoutMs = 10000;
  static constexpr uint16_t kToneMinHz = 300, kToneMaxHz = 3000;

  Output handle(uint32_t nowMs, const EncoderDecoder::Events &ev, const Values &in);

  Target target() const { return target_; }
  Item menuItem() const { return item_; }
  bool editing() const { return editMask_ != 0; }
  // True while an edited value differs from the saved one.
  bool unsaved(const Values &v) const;

  // TFT text for the current state (max 15 chars), e.g. "> SHIFT 170 Hz"
  // in the list, "MARK 2135 Hz*" while editing (* = not saved yet);
  // empty for None/Speed.
  void describe(const Values &v, char *out, size_t size) const;

 private:
  static uint8_t maskFor(Target t);
  void startEdit(Target t, const Values &v, uint32_t nowMs);
  void endEdit() { editMask_ = 0; }
  void change(Output &out, int8_t steps);
  void setDefault(Output &out);
  void revert(Output &out);

  Target target_ = Target::None;
  Item item_ = Item::Mark;
  uint32_t lastUseMs_ = 0;
  Values original_;      // saved values when the edit started
  uint8_t editMask_ = 0; // field of the item being edited
};
