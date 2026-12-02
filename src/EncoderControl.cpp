#include "EncoderControl.h"

namespace {

int32_t clampInt(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

} // namespace

EncoderControl::Output EncoderControl::handle(uint32_t nowMs, const EncoderDecoder::Events &ev,
                                              bool cwMode, uint8_t speedWpm, uint16_t pitchHz) {
  Output out;
  if (ev.longPress) out.toggleTheme = true;

  if (!cwMode) {
    target_ = Target::None;
    return out;
  }
  if (target_ == Target::None) target_ = Target::Speed;

  if (ev.click) {
    target_ = target_ == Target::Pitch ? Target::Speed : Target::Pitch;
    lastPitchUseMs_ = nowMs;
  }
  if (target_ == Target::Pitch && ev.steps == 0 && nowMs - lastPitchUseMs_ >= kPitchTimeoutMs) {
    target_ = Target::Speed;
  }

  if (ev.steps != 0) {
    if (target_ == Target::Pitch) {
      lastPitchUseMs_ = nowMs;
      // Snap to the 10 Hz grid, so an odd stored pitch lines up.
      const int32_t base = (pitchHz + kPitchStepHz / 2) / kPitchStepHz * kPitchStepHz;
      const int32_t next = clampInt(base + ev.steps * kPitchStepHz, kMinPitchHz, kMaxPitchHz);
      if (next != pitchHz) {
        out.setPitch = true;
        out.pitchHz = static_cast<uint16_t>(next);
      }
    } else {
      const int32_t next = clampInt(speedWpm + ev.steps, kMinWpm, kMaxWpm);
      if (next != speedWpm) {
        out.setSpeed = true;
        out.speedWpm = static_cast<uint8_t>(next);
      }
    }
  }
  return out;
}
