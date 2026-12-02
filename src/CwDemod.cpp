#include "CwDemod.h"

#include "Morse.h"

#include <math.h>
#include <string.h>

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kWindowMs = 8.0f;
constexpr float kOnFraction = 0.55f;
constexpr float kOffFraction = 0.40f;
constexpr float kSquelchOpen = 3.8f;  // noise alone measured up to 3.2
constexpr float kSquelchClose = 2.5f;
constexpr uint32_t kSquelchHoldMs = 2000; // keep a half-received character
constexpr float kMinDitMs = 20.0f;  // 60 WPM
constexpr float kMaxDitMs = 240.0f; // 5 WPM

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

} // namespace

bool CwDemod::configure(float sampleRate, float pitchHz, float initialWpm) {
  enabled_ = false;
  if (sampleRate < 2000 || pitchHz <= 0 || pitchHz >= sampleRate / 2 || initialWpm <= 0) {
    return false;
  }
  const uint16_t window = static_cast<uint16_t>(sampleRate * kWindowMs / 1000.0f + 0.5f);
  const uint16_t perMs = static_cast<uint16_t>(sampleRate / 1000.0f + 0.5f);
  if (window < 8 || window > MAX_WINDOW || perMs == 0) return false;
  sampleRate_ = sampleRate;
  window_ = window;
  samplesPerMs_ = perMs;
  const float w = 2.0f * kPi * pitchHz / sampleRate;
  stepRe_ = cosf(w);
  stepIm_ = -sinf(w);
  initialDitMs_ = clampf(1200.0f / initialWpm, kMinDitMs, kMaxDitMs);
  reset();
  enabled_ = true;
  return true;
}

bool CwDemod::retune(float pitchHz) {
  if (!enabled_ || pitchHz <= 0 || pitchHz >= sampleRate_ / 2) return false;
  const float w = 2.0f * kPi * pitchHz / sampleRate_;
  stepRe_ = cosf(w);
  stepIm_ = -sinf(w);
  return true;
}

void CwDemod::reset() {
  re_ = 1;
  im_ = 0;
  memset(histI_, 0, sizeof(histI_));
  memset(histQ_, 0, sizeof(histQ_));
  sumI_ = sumQ_ = 0;
  pos_ = filled_ = msCounter_ = 0;
  renorm_ = 0;
  dc_ = 0;
  dcInit_ = false;
  smooth_ = 0;
  pendingMs_ = 0;
  upMs_ = 0;
  envInit_ = false;
  peak_ = floor_ = 0;
  squelchOpen_ = false;
  closedMs_ = 0;
  keyDown_ = false;
  stateMs_ = 0;
  ditMs_ = initialDitMs_;
  markCount_ = markPos_ = 0;
  patternLen_ = 0;
  pattern_[0] = '\0';
  wordSpaceDue_ = false;
}

float CwDemod::quality() const { return floor_ > 1e-9f ? peak_ / floor_ : 0; }

bool CwDemod::emitChar(char &ascii) {
  if (patternLen_ == 0) return false;
  pattern_[patternLen_] = '\0';
  const char c = Morse::decodePattern(pattern_);
  patternLen_ = 0;
  wordSpaceDue_ = true;
  ascii = c != 0 ? c : '*'; // unknown pattern stays visible
  return true;
}

bool CwDemod::process(float sample, char &ascii) {
  if (!enabled_) return false;
  if (!dcInit_) {
    dc_ = sample;
    dcInit_ = true;
  }
  dc_ += (sample - dc_) * 0.001f;
  const float x = sample - dc_;

  const float i = x * re_;
  const float q = x * im_;
  sumI_ += i - histI_[pos_];
  sumQ_ += q - histQ_[pos_];
  histI_[pos_] = i;
  histQ_[pos_] = q;
  if (++pos_ >= window_) pos_ = 0;
  const float nextRe = re_ * stepRe_ - im_ * stepIm_;
  im_ = re_ * stepIm_ + im_ * stepRe_;
  re_ = nextRe;
  if (++renorm_ >= 1024) {
    renorm_ = 0;
    const float mag = sqrtf(re_ * re_ + im_ * im_);
    re_ /= mag;
    im_ /= mag;
  }
  if (filled_ < window_) {
    ++filled_;
    return false;
  }
  if (++msCounter_ < samplesPerMs_) return false;
  msCounter_ = 0;
  return tickMs(ascii);
}

bool CwDemod::tickMs(char &ascii) {
  // Amplitude of the tone over the last window (sine of amplitude A -> A),
  // then a speed-adaptive low-pass (tau ~ dit/6, 2..20 ms).
  const float raw = 2.0f * sqrtf(sumI_ * sumI_ + sumQ_ * sumQ_) / window_;
  const float tau = clampf(ditMs_ / 6.0f, 2.0f, 20.0f);
  if (!envInit_) {
    smooth_ = raw;
    envInit_ = true;
  }
  smooth_ += (raw - smooth_) / tau;
  const float env = smooth_;
  if (!keyDown_) upMs_++;

  // Peak: instant attack, ~3 s decay toward the floor. Floor: mean of the
  // envelope while the key is up (~100 ms average); key-down samples are
  // excluded so a steady signal does not lift it.
  if (env > peak_) {
    peak_ = env;
  } else {
    peak_ -= (peak_ - floor_) * (1.0f / 3000.0f);
  }
  if (floor_ <= 0) {
    floor_ = env;
  } else if (!keyDown_ && static_cast<float>(upMs_) > 3.0f * tau + 5.0f) {
    // Unbiased mean of the gap, skipping the decay after a mark.
    floor_ += (env - floor_) * 0.01f;
  }

  const float ratio = peak_ / (floor_ + 1e-9f);
  if (squelchOpen_ ? ratio < kSquelchClose : ratio > kSquelchOpen) {
    squelchOpen_ = !squelchOpen_;
    closedMs_ = 0;
  }
  if (!squelchOpen_) {
    if (closedMs_ < kSquelchHoldMs && ++closedMs_ == kSquelchHoldMs) {
      if (keyDown_) upMs_ = 0;
      keyDown_ = false;
      stateMs_ = 0;
      pendingMs_ = 0;
      patternLen_ = 0;
    }
    return false;
  }

  const float span = peak_ - floor_;
  const bool down = keyDown_ ? env > floor_ + kOffFraction * span
                             : env > floor_ + kOnFraction * span;
  stateMs_++;

  // Debounce: accept a change only after it persisted for 1/8 dit.
  if (down != keyDown_) {
    pendingMs_++;
  } else {
    pendingMs_ = 0;
  }
  const uint32_t debounceMs = static_cast<uint32_t>(clampf(ditMs_ / 8.0f, 2.0f, 15.0f));
  if (pendingMs_ >= debounceMs) {
    // The new state began pendingMs_ ago: move that time to it.
    const float duration = static_cast<float>(stateMs_ - pendingMs_);
    keyDown_ = down;
    stateMs_ = pendingMs_;
    if (!down) upMs_ = pendingMs_;
    pendingMs_ = 0;
    if (!down) {
      // A mark just ended: classify it and follow the sender's speed.
      if (duration < fmaxf(6.0f, ditMs_ / 3.0f)) return false; // click
      marks_[markPos_] = duration;
      markPos_ = (markPos_ + 1) % MARK_HISTORY;
      if (markCount_ < MARK_HISTORY) markCount_++;
      float shortest = duration, longest = duration;
      for (uint8_t k = 0; k < markCount_; ++k) {
        shortest = fminf(shortest, marks_[k]);
        longest = fmaxf(longest, marks_[k]);
      }
      const float boundary =
          longest > 2.2f * shortest ? sqrtf(shortest * longest) : 2.0f * ditMs_;
      if (duration < boundary) {
        if (patternLen_ < sizeof(pattern_) - 1) pattern_[patternLen_++] = '.';
        ditMs_ += (duration - ditMs_) * 0.2f;
      } else {
        if (patternLen_ < sizeof(pattern_) - 1) pattern_[patternLen_++] = '-';
        ditMs_ += (duration / 3.0f - ditMs_) * 0.2f;
      }
      ditMs_ = clampf(ditMs_, kMinDitMs, kMaxDitMs);
    }
    return false;
  }

  if (!keyDown_) {
    const float gap = static_cast<float>(stateMs_);
    if (patternLen_ > 0 && gap > 2.0f * ditMs_) return emitChar(ascii);
    if (wordSpaceDue_ && gap > 5.0f * ditMs_) {
      wordSpaceDue_ = false;
      ascii = ' ';
      return true;
    }
  }
  return false;
}
