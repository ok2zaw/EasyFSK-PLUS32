#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// RTTY (ITA2 / US-TTY Baudot, 5N1.5) audio demodulator and decoder.
// Plain C++ with no Arduino dependency, so it runs in host unit tests.
//
// Signal path, per audio sample:
//   - Mark and space tones are mixed to baseband (I/Q) by two oscillators.
//   - Each I/Q pair is integrated over exactly one bit period (boxcar =
//     matched filter for a rectangular bit).
//   - Decision = (|mark| - |space|) / (|mark| + |space|), level independent
//     (no AGC or threshold needed); positive = mark.
//   - UART-style framing: a mark->space crossing starts a character. With the
//     one-bit filter delay, sampling one half bit after that crossing and
//     then every bit period hits the matched-filter peak of each bit.
//     Start must be space, stop must be mark, else the frame is dropped.
//   - Squelch: tone power (mark + space) against two reference filters of
//     the same bandwidth one shift below and above the signal. Noise gives
//     a ratio near 1 whatever the audio bandwidth; no characters are
//     produced until the smoothed ratio exceeds about 6 dB.
//   - Baudot letters/figures shift with unshift-on-space (USOS).
// ---------------------------------------------------------------------------

class RttyDemod {
 public:
  static constexpr uint16_t MAX_BIT_SAMPLES = 256;

  // Returns false (and stays disabled) if the bit period does not fit
  // MAX_BIT_SAMPLES or the parameters are not usable.
  bool configure(float sampleRate, float baud, float markHz, float spaceHz,
                 bool reverse = false);

  // Moves both tones (and the squelch reference filters) without resetting
  // the decoder state, so a character in progress survives; used by AFC.
  // The shift must stay the same. Returns false if not configured or the
  // new tones are unusable.
  bool retune(float markHz, float spaceHz);
  void reset();

  // Feeds one audio sample (any scale; DC is removed). Returns true and sets
  // `ascii` when a character was decoded: printable ASCII, '\r' or '\n'.
  bool process(float sample, char &ascii);

  bool signalPresent() const { return squelchOpen_; }
  float quality() const { return quality_; } // tone/reference power ratio, smoothed
  uint32_t framingErrors() const { return framingErrors_; }

 private:
  enum class Frame : uint8_t { Idle, Receiving };

  struct Tone {
    float stepRe = 1, stepIm = 0; // per-sample phasor rotation
    float re = 1, im = 0;         // oscillator phasor
    float sumI = 0, sumQ = 0;
    float histI[MAX_BIT_SAMPLES] = {};
    float histQ[MAX_BIT_SAMPLES] = {};
    void setup(float hz, float sampleRate);
    void setFrequency(float hz, float sampleRate); // keeps phase and history
    void clear();
    float update(float x, uint16_t pos); // returns |integrated|^2
  };

  bool decodeBaudot(uint8_t code, char &ascii);

  bool enabled_ = false;
  bool reverse_ = false;
  float sampleRate_ = 0;
  float shiftHz_ = 0;
  float samplesPerBit_ = 0;
  uint16_t bitSamples_ = 0;
  uint16_t pos_ = 0;
  uint32_t samplesSeen_ = 0;
  Tone mark_;
  Tone space_;
  Tone refLow_;
  Tone refHigh_;
  float signalAvg_ = 0;
  float referenceAvg_ = 0;
  float dc_ = 0;
  uint32_t renormCounter_ = 0;

  float quality_ = 0;
  bool squelchOpen_ = false;
  float previousDecision_ = 0;

  Frame frame_ = Frame::Idle;
  float frameClock_ = 0;   // samples since the start crossing
  float nextSampleAt_ = 0; // frameClock_ value of the next bit decision
  uint8_t bitIndex_ = 0;   // 0 = start, 1..5 = data, 6 = stop
  uint8_t code_ = 0;
  bool figures_ = false;
  uint32_t framingErrors_ = 0;
};
