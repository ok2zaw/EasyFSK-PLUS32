#include "EncoderControl.h"

#include <stdio.h>
#include <stdlib.h>

namespace {

using Target = EncoderControl::Target;
using Item = EncoderControl::Item;

int32_t clampInt(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

constexpr uint16_t kShifts[] = {170, 200, 425, 450, 850};
constexpr uint16_t kBauds[] = {4545, 5000, 7500};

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

Target targetFor(Item item) {
  switch (item) {
    case Item::Mark: return Target::Mark;
    case Item::Shift: return Target::Shift;
    case Item::Baud: return Target::Baud;
    case Item::Rev: return Target::Rev;
    case Item::Afc: return Target::Afc;
    default: return Target::Menu;
  }
}

bool isRttyEdit(Target t) {
  return (t >= Target::Mark && t <= Target::Rev) || t == Target::Afc;
}

} // namespace

uint8_t EncoderControl::maskFor(Target t) {
  switch (t) {
    case Target::Pitch: return kPitch;
    case Target::Mark:
    case Target::Shift: return kTones;
    case Target::Baud: return kBaud;
    case Target::Rev: return kRev;
    case Target::Afc: return kAfc;
    default: return 0;
  }
}

void EncoderControl::startEdit(Target t, const Values &v, uint32_t nowMs) {
  target_ = t;
  original_ = v;
  editMask_ = maskFor(t);
  lastUseMs_ = nowMs;
}

bool EncoderControl::unsaved(const Values &v) const {
  if (editMask_ & kPitch) return v.pitchHz != original_.pitchHz;
  if (editMask_ & kTones) return v.markHz != original_.markHz || v.spaceHz != original_.spaceHz;
  if (editMask_ & kBaud) return v.baudX100 != original_.baudX100;
  if (editMask_ & kRev) return v.rxReverse != original_.rxReverse;
  if (editMask_ & kAfc) return v.afc != original_.afc;
  return false;
}

void EncoderControl::revert(Output &out) {
  if (!unsaved(out.values)) {
    endEdit();
    return;
  }
  Values &v = out.values;
  if (editMask_ & kPitch) v.pitchHz = original_.pitchHz;
  if (editMask_ & kTones) {
    v.markHz = original_.markHz;
    v.spaceHz = original_.spaceHz;
  }
  if (editMask_ & kBaud) v.baudX100 = original_.baudX100;
  if (editMask_ & kRev) v.rxReverse = original_.rxReverse;
  if (editMask_ & kAfc) v.afc = original_.afc;
  out.preview |= editMask_;
  endEdit();
}

EncoderControl::Output EncoderControl::handle(uint32_t nowMs, const EncoderDecoder::Events &ev,
                                              const Values &in) {
  Output out;
  out.values = in;
  const Target home = in.cw ? Target::Speed : Target::None;

  // RX mode switched under us (e.g. from the web): drop the other mode's
  // state, reverting an unconfirmed edit.
  const bool cwState = target_ == Target::Speed || target_ == Target::Pitch;
  const bool rttyState = isRttyEdit(target_) || target_ == Target::Menu;
  if ((in.cw && rttyState) || (!in.cw && cwState)) {
    revert(out);
    target_ = home;
  }
  if (target_ == Target::None && in.cw) target_ = Target::Speed;

  const bool active = ev.steps != 0 || ev.click || ev.longPress || ev.hold;
  if (active) lastUseMs_ = nowMs;

  if (ev.hold) {
    revert(out);
    target_ = Target::PcLevel;
    return out;
  }

  if (ev.click) {
    switch (target_) {
      case Target::None: // RTTY: open the list
        target_ = Target::Menu;
        item_ = Item::Mark;
        break;
      case Target::Menu:
        if (item_ == Item::Exit) {
          target_ = Target::None;
        } else {
          startEdit(targetFor(item_), in, nowMs);
        }
        break;
      case Target::Speed:
        startEdit(Target::Pitch, in, nowMs);
        break;
      case Target::PcLevel:
        target_ = home;
        break;
      default: // editing: confirm
        if (unsaved(in)) out.save |= editMask_;
        endEdit();
        target_ = isRttyEdit(target_) ? Target::Menu : home;
        break;
    }
    return out;
  }

  if (ev.longPress) {
    if (editMask_ != 0 || target_ == Target::PcLevel) {
      setDefault(out);
    } else {
      out.toggleTheme = true;
    }
    return out;
  }

  if (!active) {
    const bool temporary = target_ != Target::None && target_ != Target::Speed;
    if (temporary && nowMs - lastUseMs_ >= kTimeoutMs) {
      revert(out); // unconfirmed change is dropped
      target_ = home;
    }
    return out;
  }

  if (ev.steps != 0) change(out, ev.steps);
  return out;
}

void EncoderControl::change(Output &out, int8_t steps) {
  Values &v = out.values;
  switch (target_) {
    case Target::Menu:
      item_ = static_cast<Item>(clampInt(static_cast<int>(item_) + steps, 0, kItemCount - 1));
      break;
    case Target::Speed: {
      const int32_t next = clampInt(v.speedWpm + steps, 5, 99);
      if (next != v.speedWpm) {
        v.speedWpm = static_cast<uint8_t>(next);
        out.save |= kSpeed;
      }
      break;
    }
    case Target::PcLevel: {
      const int32_t next = clampInt(v.pcLevelPct + steps * 2, 0, 100);
      if (next != v.pcLevelPct) {
        v.pcLevelPct = static_cast<uint8_t>(next);
        out.save |= kPcLevel;
      }
      break;
    }
    case Target::Pitch: {
      // Snap to the 10 Hz grid, so an odd stored pitch lines up.
      const int32_t base = (v.pitchHz + 5) / 10 * 10;
      const int32_t next = clampInt(base + steps * 10, 300, 1200);
      if (next != v.pitchHz) {
        v.pitchHz = static_cast<uint16_t>(next);
        out.preview |= kPitch;
      }
      break;
    }
    case Target::Mark: {
      // No grid snap: keeps the standard 2125 Hz family (2125, 2135, ...).
      const int32_t shift = static_cast<int32_t>(v.spaceHz) - v.markHz;
      const uint16_t oldMark = v.markHz;
      placeTones(v, v.markHz + steps * 10, shift);
      if (v.markHz != oldMark) out.preview |= kTones;
      break;
    }
    case Target::Shift: {
      const int32_t shift = static_cast<int32_t>(v.spaceHz) - v.markHz;
      const int sign = shift < 0 ? -1 : 1;
      const int n = static_cast<int>(sizeof(kShifts) / sizeof(kShifts[0]));
      const int idx = clampInt(nearestIndex(kShifts, abs(shift)) + steps, 0, n - 1);
      const uint16_t oldMark = v.markHz, oldSpace = v.spaceHz;
      placeTones(v, v.markHz, sign * kShifts[idx]);
      if (v.markHz != oldMark || v.spaceHz != oldSpace) out.preview |= kTones;
      break;
    }
    case Target::Baud: {
      const int n = static_cast<int>(sizeof(kBauds) / sizeof(kBauds[0]));
      const int idx = clampInt(nearestIndex(kBauds, v.baudX100) + steps, 0, n - 1);
      if (kBauds[idx] != v.baudX100) {
        v.baudX100 = kBauds[idx];
        out.preview |= kBaud;
      }
      break;
    }
    case Target::Rev:
      if (steps % 2 != 0) {
        v.rxReverse = !v.rxReverse;
        out.preview |= kRev;
      }
      break;
    case Target::Afc:
      if (steps % 2 != 0) {
        v.afc = !v.afc;
        out.preview |= kAfc;
      }
      break;
    case Target::None:
      break;
  }
}

void EncoderControl::setDefault(Output &out) {
  Values &v = out.values;
  switch (target_) {
    case Target::Pitch: v.pitchHz = kDefaultPitchHz; break;
    case Target::PcLevel:
      v.pcLevelPct = kDefaultPcLevelPct;
      out.save |= kPcLevel; // live value
      return;
    case Target::Mark:
      placeTones(v, kDefaultMarkHz, static_cast<int32_t>(v.spaceHz) - v.markHz);
      break;
    case Target::Shift:
      placeTones(v, v.markHz, (v.spaceHz < v.markHz ? -1 : 1) * kDefaultShiftHz);
      break;
    case Target::Baud: v.baudX100 = kDefaultBaudX100; break;
    case Target::Rev: v.rxReverse = false; break;
    case Target::Afc: v.afc = false; break;
    default: return;
  }
  out.preview |= editMask_; // re-applying an unchanged value is harmless
}

void EncoderControl::describe(const Values &v, char *out, size_t size) const {
  if (size == 0) return;
  out[0] = '\0';
  const char *mark = editMask_ != 0 && unsaved(v) ? "*" : "";
  const int shift = abs(static_cast<int>(v.spaceHz) - v.markHz);
  switch (target_) {
    case Target::Menu:
      switch (item_) {
        case Item::Mark: snprintf(out, size, "> MARK %u", static_cast<unsigned>(v.markHz)); break;
        case Item::Shift: snprintf(out, size, "> SHIFT %d", shift); break;
        case Item::Baud:
          snprintf(out, size, "> BAUD %u.%02u", static_cast<unsigned>(v.baudX100 / 100),
                   static_cast<unsigned>(v.baudX100 % 100));
          break;
        case Item::Rev: snprintf(out, size, "> REV %s", v.rxReverse ? "ON" : "OFF"); break;
        case Item::Afc: snprintf(out, size, "> AFC %s", v.afc ? "ON" : "OFF"); break;
        case Item::Exit: snprintf(out, size, "> EXIT"); break;
      }
      break;
    case Target::Pitch:
      snprintf(out, size, "PITCH %u Hz%s", static_cast<unsigned>(v.pitchHz), mark);
      break;
    case Target::PcLevel:
      snprintf(out, size, "PC AF %u%%", static_cast<unsigned>(v.pcLevelPct));
      break;
    case Target::Mark: snprintf(out, size, "MARK %u Hz%s", static_cast<unsigned>(v.markHz), mark); break;
    case Target::Shift: snprintf(out, size, "SHIFT %d Hz%s", shift, mark); break;
    case Target::Baud:
      snprintf(out, size, "BAUD %u.%02u%s", static_cast<unsigned>(v.baudX100 / 100),
               static_cast<unsigned>(v.baudX100 % 100), mark);
      break;
    case Target::Rev: snprintf(out, size, "REV %s%s", v.rxReverse ? "ON" : "OFF", mark); break;
    case Target::Afc: snprintf(out, size, "AFC %s%s", v.afc ? "ON" : "OFF", mark); break;
    case Target::None:
    case Target::Speed:
      break;
  }
}
