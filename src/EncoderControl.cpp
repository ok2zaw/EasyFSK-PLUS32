#include "EncoderControl.h"

namespace {

int32_t clampInt(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

} // namespace

EncoderControl::Output EncoderControl::handle(uint32_t nowMs, const EncoderDecoder::Events &ev,
                                              bool cwMode, uint8_t speedWpm, uint16_t pitchHz,
                                              uint8_t pcLevelPct) {
  Output out;
  if (ev.longPress) out.toggleTheme = true;
  const Target home = cwMode ? Target::Speed : Target::None;

  if (ev.hold) {
    target_ = Target::PcLevel;
    lastPitchUseMs_ = nowMs;
  } else if (target_ == Target::PcLevel) {
    if (ev.click) {
      target_ = home;
      return out; // the press only leaves the level mode
    }
  } else if (!cwMode) {
    target_ = Target::None;
  } else {
    if (target_ == Target::None) target_ = Target::Speed;
    if (ev.click) {
      target_ = target_ == Target::Pitch ? Target::Speed : Target::Pitch;
      lastPitchUseMs_ = nowMs;
    }
  }
  if (target_ == Target::Pitch && !cwMode) target_ = home;

  // Temporary targets fall back after 10 s without use.
  if ((target_ == Target::Pitch || target_ == Target::PcLevel) && ev.steps == 0 &&
      nowMs - lastPitchUseMs_ >= kPitchTimeoutMs) {
    target_ = home;
  }

  if (ev.steps == 0) return out;
  switch (target_) {
    case Target::PcLevel: {
      lastPitchUseMs_ = nowMs;
      const int32_t next = clampInt(pcLevelPct + ev.steps * kPcLevelStepPct, 0, 100);
      if (next != pcLevelPct) {
        out.setPcLevel = true;
        out.pcLevelPct = static_cast<uint8_t>(next);
      }
      break;
    }
    case Target::Pitch: {
      lastPitchUseMs_ = nowMs;
      // Snap to the 10 Hz grid, so an odd stored pitch lines up.
      const int32_t base = (pitchHz + kPitchStepHz / 2) / kPitchStepHz * kPitchStepHz;
      const int32_t next = clampInt(base + ev.steps * kPitchStepHz, kMinPitchHz, kMaxPitchHz);
      if (next != pitchHz) {
        out.setPitch = true;
        out.pitchHz = static_cast<uint16_t>(next);
      }
      break;
    }
    case Target::Speed: {
      const int32_t next = clampInt(speedWpm + ev.steps, kMinWpm, kMaxWpm);
      if (next != speedWpm) {
        out.setSpeed = true;
        out.speedWpm = static_cast<uint8_t>(next);
      }
      break;
    }
    case Target::None:
      break;
  }
  return out;
}
