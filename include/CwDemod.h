#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// CW (Morse) audio demodulator and decoder. Plain C++ with no Arduino
// dependency, so it runs in host unit tests.
//
// Signal path:
//   - The tone at the configured pitch is mixed to baseband (I/Q) and
//     integrated over 8 ms (about +/-60 Hz usable bandwidth); its magnitude,
//     taken every millisecond, is the envelope.
//   - Adaptive threshold: a peak tracker (fast attack, ~3 s decay) and a
//     noise floor (mean envelope in gaps, after the mark has decayed). Key down above 55 %,
//     key up below 40 % between floor and peak (hysteresis).
//   - Squelch: opens when the peak is 5x (14 dB) above the floor, closes
//     below 3x; a character in progress is dropped after 2 s closed.
//   - Timing: when the last 12 marks contain two clearly different lengths
//     (ratio > 2.2), the dit/dah boundary is their geometric mean, so the
//     decoder locks onto a sender much faster or slower than the initial
//     guess; otherwise the boundary is 2 dits. The dit length follows the
//     received elements (exponential average); wpm() = 1200 / dit ms.
//   - Noise robustness: the envelope is low-passed with a time constant of
//     about 1/6 dit, and a key change only counts once it has lasted 1/8
//     dit (the measured durations are corrected for that delay).
//   - A gap above 2 dits ends a character, above 5 dits a word. Marks
//     shorter than a third of a dit (min 6 ms) are ignored as clicks.
// ---------------------------------------------------------------------------

class CwDemod {
 public:
  // Returns false (and stays disabled) for unusable parameters.
  bool configure(float sampleRate, float pitchHz, float initialWpm);
  // Moves the pitch without resetting timing/threshold state (AFC).
  bool retune(float pitchHz);
  void reset();

  // Feeds one audio sample (any scale; DC is removed). Returns true and sets
  // `ascii` when a character or a word space was decoded.
  bool process(float sample, char &ascii);

  bool signalPresent() const { return squelchOpen_; }
  float wpm() const { return 1200.0f / ditMs_; }
  float quality() const; // peak/floor amplitude ratio (1 = noise only)

 private:
  static constexpr uint16_t MAX_WINDOW = 128;

  bool tickMs(char &ascii); // envelope decision, once per millisecond
  bool emitChar(char &ascii);

  bool enabled_ = false;
  float sampleRate_ = 0;
  float initialDitMs_ = 60;
  uint16_t window_ = 0;
  uint16_t samplesPerMs_ = 0;

  // mixer + boxcar
  float stepRe_ = 1, stepIm_ = 0, re_ = 1, im_ = 0;
  float histI_[MAX_WINDOW] = {};
  float histQ_[MAX_WINDOW] = {};
  float sumI_ = 0, sumQ_ = 0;
  uint16_t pos_ = 0;
  uint16_t filled_ = 0;
  uint16_t msCounter_ = 0;
  uint32_t renorm_ = 0;
  float dc_ = 0;
  bool dcInit_ = false;

  // envelope statistics
  float smooth_ = 0;     // speed-adaptive low-pass of the envelope
  uint32_t pendingMs_ = 0; // how long the raw decision has disagreed
  float peak_ = 0;
  float floor_ = 0;
  bool squelchOpen_ = false;
  uint32_t closedMs_ = 0;
  uint32_t upMs_ = 0;      // time since the key last went up (floor gating)
  bool envInit_ = false;

  // timing
  bool keyDown_ = false;
  uint32_t stateMs_ = 0; // duration of the current key state
  float ditMs_ = 60;
  static constexpr uint8_t MARK_HISTORY = 12;
  float marks_[MARK_HISTORY] = {};
  uint8_t markCount_ = 0;
  uint8_t markPos_ = 0;
  char pattern_[8] = {};
  uint8_t patternLen_ = 0;
  bool wordSpaceDue_ = false; // a character was sent since the last space
};
