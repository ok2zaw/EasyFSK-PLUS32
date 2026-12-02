#include "EncoderControl.h"

#include <stdio.h>
#include <stdlib.h>

namespace {

int32_t clampInt(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

constexpr uint16_t kShifts[] = {170, 200, 425, 450, 850};
constexpr uint16_t kBauds[] = {4545, 5000, 7500};

// Index of the list entry closest to `value`.
template <size_t N>
int nearestIndex(const uint16_t (&list)[N], int value) {
  int best = 0;
  for (size_t i = 1; i < N; ++i) {
    if (abs(static_cast<int>(list[i]) - value) < abs(static_cast<int>(list[best]) - value)) {
      best = static_cast<int>(i);
    }
  }
  return best;
}

// Moves the tone pair so the mark is `mark`, keeping the signed shift and
// both tones inside the allowed range.
void placeTones(EncoderControl::Values &v, int32_t mark, int32_t shift) {
  const int32_t lo = EncoderControl::kToneMinHz - (shift < 0 ? shift : 0);
  const int32_t hi = EncoderControl::kToneMaxHz - (shift > 0 ? shift : 0);
  mark = clampInt(mark, lo, hi);
  v.markHz = static_cast<uint16_t>(mark);
  v.spaceHz = static_cast<uint16_t>(mark + shift);
}

} // namespace

EncoderControl::Output EncoderControl::handle(uint32_t nowMs, const EncoderDecoder::Events &ev,
                                              const Values &in) {
  Output out;
  out.values = in;
  const Target home = in.cw ? Target::Speed : Target::None;

  // Mode changed under an edit (e.g. RX mode switched from the web):
  // drop targets of the other mode.
  const bool cwTarget = target_ == Target::Speed || target_ == Target::Pitch;
  const bool rttyTarget = target_ >= Target::Mark;
  if ((in.cw && rttyTarget) || (!in.cw && cwTarget)) target_ = home;
  if (target_ == Target::None && in.cw) target_ = Target::Speed;

  if (ev.hold) {
    target_ = Target::PcLevel;
    lastUseMs_ = nowMs;
  } else if (ev.click) {
    lastUseMs_ = nowMs;
    switch (target_) {
      case Target::PcLevel: target_ = home; break;
      case Target::Speed: target_ = Target::Pitch; break;
      case Target::Pitch: target_ = Target::Speed; break;
      case Target::None: target_ = Target::Mark; break;
      case Target::Mark: target_ = Target::Shift; break;
      case Target::Shift: target_ = Target::Baud; break;
      case Target::Baud: target_ = Target::Rev; break;
      case Target::Rev: target_ = Target::None; break;
    }
  } else if (ev.longPress) {
    if (temporary()) {
      lastUseMs_ = nowMs;
      resetToDefault(out);
    } else {
      out.toggleTheme = true;
    }
  }

  if (temporary() && ev.steps == 0 && !ev.click && !ev.hold && !ev.longPress &&
      nowMs - lastUseMs_ >= kTimeoutMs) {
    target_ = home;
  }
  if (ev.steps != 0) {
    if (temporary()) lastUseMs_ = nowMs;
    change(out, ev.steps);
  }
  return out;
}

void EncoderControl::change(Output &out, int8_t steps) {
  Values &v = out.values;
  switch (target_) {
    case Target::Speed: {
      const int32_t next = clampInt(v.speedWpm + steps, 5, 99);
      if (next != v.speedWpm) {
        v.speedWpm = static_cast<uint8_t>(next);
        out.changed |= kSpeed;
      }
      break;
    }
    case Target::Pitch: {
      // Snap to the 10 Hz grid, so an odd stored pitch lines up.
      const int32_t base = (v.pitchHz + 5) / 10 * 10;
      const int32_t next = clampInt(base + steps * 10, 300, 1200);
      if (next != v.pitchHz) {
        v.pitchHz = static_cast<uint16_t>(next);
        out.changed |= kPitch;
      }
      break;
    }
    case Target::PcLevel: {
      const int32_t next = clampInt(v.pcLevelPct + steps * 2, 0, 100);
      if (next != v.pcLevelPct) {
        v.pcLevelPct = static_cast<uint8_t>(next);
        out.changed |= kPcLevel;
      }
      break;
    }
    case Target::Mark: {
      const int32_t shift = static_cast<int32_t>(v.spaceHz) - v.markHz;
      // No grid snap: keeps the standard 2125 Hz family (2125, 2135, ...).
      const uint16_t oldMark = v.markHz, oldSpace = v.spaceHz;
      placeTones(v, v.markHz + steps * 10, shift);
      if (v.markHz != oldMark || v.spaceHz != oldSpace) out.changed |= kTones;
      break;
    }
    case Target::Shift: {
      const int32_t shift = static_cast<int32_t>(v.spaceHz) - v.markHz;
      const int sign = shift < 0 ? -1 : 1;
      const int n = static_cast<int>(sizeof(kShifts) / sizeof(kShifts[0]));
      const int idx = clampInt(nearestIndex(kShifts, abs(shift)) + steps, 0, n - 1);
      const uint16_t oldMark = v.markHz, oldSpace = v.spaceHz;
      placeTones(v, v.markHz, sign * kShifts[idx]);
      if (v.markHz != oldMark || v.spaceHz != oldSpace) out.changed |= kTones;
      break;
    }
    case Target::Baud: {
      const int n = static_cast<int>(sizeof(kBauds) / sizeof(kBauds[0]));
      const int idx = clampInt(nearestIndex(kBauds, v.baudX100) + steps, 0, n - 1);
      if (kBauds[idx] != v.baudX100) {
        v.baudX100 = kBauds[idx];
        out.changed |= kBaud;
      }
      break;
    }
    case Target::Rev:
      // Any odd number of steps flips it.
      if (steps % 2 != 0) {
        v.rxReverse = !v.rxReverse;
        out.changed |= kRev;
      }
      break;
    case Target::None:
      break;
  }
}

void EncoderControl::resetToDefault(Output &out) {
  Values &v = out.values;
  switch (target_) {
    case Target::Pitch:
      if (v.pitchHz != kDefaultPitchHz) out.changed |= kPitch;
      v.pitchHz = kDefaultPitchHz;
      break;
    case Target::PcLevel:
      if (v.pcLevelPct != kDefaultPcLevelPct) out.changed |= kPcLevel;
      v.pcLevelPct = kDefaultPcLevelPct;
      break;
    case Target::Mark: {
      const int32_t shift = static_cast<int32_t>(v.spaceHz) - v.markHz;
      const uint16_t oldMark = v.markHz, oldSpace = v.spaceHz;
      placeTones(v, kDefaultMarkHz, shift);
      if (v.markHz != oldMark || v.spaceHz != oldSpace) out.changed |= kTones;
      break;
    }
    case Target::Shift: {
      const int sign = v.spaceHz < v.markHz ? -1 : 1;
      const uint16_t oldMark = v.markHz, oldSpace = v.spaceHz;
      placeTones(v, v.markHz, sign * kDefaultShiftHz);
      if (v.markHz != oldMark || v.spaceHz != oldSpace) out.changed |= kTones;
      break;
    }
    case Target::Baud:
      if (v.baudX100 != kDefaultBaudX100) out.changed |= kBaud;
      v.baudX100 = kDefaultBaudX100;
      break;
    case Target::Rev:
      if (v.rxReverse) out.changed |= kRev;
      v.rxReverse = false;
      break;
    case Target::None:
    case Target::Speed:
      break;
  }
}

void EncoderControl::describe(Target target, const Values &v, char *out, size_t size) {
  if (size == 0) return;
  out[0] = '\0';
  switch (target) {
    case Target::Pitch: snprintf(out, size, "PITCH %u Hz", static_cast<unsigned>(v.pitchHz)); break;
    case Target::PcLevel: snprintf(out, size, "PC AF %u%%", static_cast<unsigned>(v.pcLevelPct)); break;
    case Target::Mark: snprintf(out, size, "MARK %u Hz", static_cast<unsigned>(v.markHz)); break;
    case Target::Shift:
      snprintf(out, size, "SHIFT %d Hz", abs(static_cast<int>(v.spaceHz) - v.markHz));
      break;
    case Target::Baud:
      snprintf(out, size, "BAUD %u.%02u", static_cast<unsigned>(v.baudX100 / 100),
               static_cast<unsigned>(v.baudX100 % 100));
      break;
    case Target::Rev: snprintf(out, size, "REV %s", v.rxReverse ? "ON" : "OFF"); break;
    case Target::None:
    case Target::Speed:
      break;
  }
}
