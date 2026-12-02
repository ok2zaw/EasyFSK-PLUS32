#include "RttyDemod.h"

#include <math.h>
#include <string.h>

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kSquelchOpen = 4.0f;  // tone/reference power, ~6 dB
constexpr float kSquelchClose = 2.5f;
constexpr float kSquelchSmoothing = 0.0005f; // ~200 ms at 10 kHz
constexpr uint8_t LTRS = 0x1F;
constexpr uint8_t FIGS = 0x1B;

// ITA2 / US-TTY, index = 5-bit code (LSB = first data bit). 0 = no output.
const char kLetters[32] = {0,   'E', '\n', 'A', ' ', 'S', 'I', 'U', '\r', 'D', 'R',
                           'J', 'N', 'F',  'C', 'K', 'T', 'Z', 'L', 'W',  'H', 'Y',
                           'P', 'Q', 'O',  'B', 'G', 0,   'M', 'X', 'V',  0};
const char kFigures[32] = {0,   '3', '\n', '-', ' ', 0,   '8', '7', '\r', '$', '4',
                           '\'', ',', '!', ':', '(', '5', '"', ')', '2',  '#', '6',
                           '0', '1', '9',  '?', '&', 0,   '.', '/', ';',  0};

} // namespace

void RttyDemod::Tone::setup(float hz, float sampleRate) {
  setFrequency(hz, sampleRate);
  clear();
}

void RttyDemod::Tone::setFrequency(float hz, float sampleRate) {
  const float w = 2.0f * kPi * hz / sampleRate;
  stepRe = cosf(w);
  stepIm = -sinf(w);
}

void RttyDemod::Tone::clear() {
  re = 1;
  im = 0;
  sumI = sumQ = 0;
  memset(histI, 0, sizeof(histI));
  memset(histQ, 0, sizeof(histQ));
}

float RttyDemod::Tone::update(float x, uint16_t pos) {
  const float i = x * re;
  const float q = x * im;
  sumI += i - histI[pos];
  sumQ += q - histQ[pos];
  histI[pos] = i;
  histQ[pos] = q;
  const float nextRe = re * stepRe - im * stepIm;
  im = re * stepIm + im * stepRe;
  re = nextRe;
  return sumI * sumI + sumQ * sumQ;
}

bool RttyDemod::configure(float sampleRate, float baud, float markHz, float spaceHz,
                          bool reverse) {
  enabled_ = false;
  if (sampleRate <= 0 || baud <= 0 || markHz <= 0 || spaceHz <= 0 || markHz == spaceHz) {
    return false;
  }
  const float spb = sampleRate / baud;
  const uint16_t n = static_cast<uint16_t>(spb + 0.5f);
  const float shift = fabsf(spaceHz - markHz);
  const float lowTone = markHz < spaceHz ? markHz : spaceHz;
  const float highTone = markHz < spaceHz ? spaceHz : markHz;
  if (n < 8 || n > MAX_BIT_SAMPLES || highTone + shift >= sampleRate / 2 || lowTone - shift <= 0) {
    return false;
  }
  samplesPerBit_ = spb;
  bitSamples_ = n;
  reverse_ = reverse;
  sampleRate_ = sampleRate;
  shiftHz_ = shift;
  mark_.setup(markHz, sampleRate);
  space_.setup(spaceHz, sampleRate);
  refLow_.setup(lowTone - shift, sampleRate);
  refHigh_.setup(highTone + shift, sampleRate);
  reset();
  enabled_ = true;
  return true;
}

bool RttyDemod::retune(float markHz, float spaceHz) {
  if (!enabled_) return false;
  const float shift = fabsf(spaceHz - markHz);
  const float lowTone = markHz < spaceHz ? markHz : spaceHz;
  const float highTone = markHz < spaceHz ? spaceHz : markHz;
  if (fabsf(shift - shiftHz_) > 0.5f || lowTone - shift <= 0 ||
      highTone + shift >= sampleRate_ / 2) {
    return false;
  }
  mark_.setFrequency(markHz, sampleRate_);
  space_.setFrequency(spaceHz, sampleRate_);
  refLow_.setFrequency(lowTone - shift, sampleRate_);
  refHigh_.setFrequency(highTone + shift, sampleRate_);
  return true;
}

void RttyDemod::reset() {
  mark_.clear();
  space_.clear();
  refLow_.clear();
  refHigh_.clear();
  signalAvg_ = 0;
  referenceAvg_ = 0;
  dc_ = 0;
  pos_ = 0;
  samplesSeen_ = 0;
  renormCounter_ = 0;
  quality_ = 0;
  squelchOpen_ = false;
  previousDecision_ = 0;
  frame_ = Frame::Idle;
  figures_ = false;
}

bool RttyDemod::decodeBaudot(uint8_t code, char &ascii) {
  code &= 0x1F;
  if (code == LTRS) {
    figures_ = false;
    return false;
  }
  if (code == FIGS) {
    figures_ = true;
    return false;
  }
  const char c = figures_ ? kFigures[code] : kLetters[code];
  if (code == 4) figures_ = false; // unshift on space
  if (c == 0) return false;
  ascii = c;
  return true;
}

bool RttyDemod::process(float sample, char &ascii) {
  if (!enabled_) return false;

  // DC tracker (about 1.6 Hz at 10 kHz): a one-bit window is not a whole
  // number of tone cycles, so an ADC offset would leak into the filters.
  if (samplesSeen_ == 0) dc_ = sample;
  dc_ += (sample - dc_) * 0.001f;
  const float x = sample - dc_;
  const float markPower = mark_.update(x, pos_);
  const float spacePower = space_.update(x, pos_);
  const float refPower = refLow_.update(x, pos_) + refHigh_.update(x, pos_);
  if (++pos_ >= bitSamples_) pos_ = 0;
  if (samplesSeen_ < bitSamples_) ++samplesSeen_;

  // Keep the oscillators on the unit circle (float rounding drift).
  if (++renormCounter_ >= 1024) {
    renormCounter_ = 0;
    Tone *tones[] = {&mark_, &space_, &refLow_, &refHigh_};
    for (Tone *t : tones) {
      const float mag = sqrtf(t->re * t->re + t->im * t->im);
      t->re /= mag;
      t->im /= mag;
    }
  }
  if (samplesSeen_ < bitSamples_) return false; // filters still filling

  // Squelch: tone power against the reference filters, see the header.
  signalAvg_ += (markPower + spacePower - signalAvg_) * kSquelchSmoothing;
  referenceAvg_ += (refPower - referenceAvg_) * kSquelchSmoothing;
  quality_ = signalAvg_ / (referenceAvg_ + 1e-9f);
  if (squelchOpen_ ? quality_ < kSquelchClose : quality_ > kSquelchOpen) {
    squelchOpen_ = !squelchOpen_;
    if (!squelchOpen_) {
      frame_ = Frame::Idle;
      figures_ = false;
    }
  }

  const float m = sqrtf(markPower);
  const float s = sqrtf(spacePower);
  float decision = (m - s) / (m + s + 1e-9f);
  if (reverse_) decision = -decision;

  bool produced = false;
  if (frame_ == Frame::Idle) {
    if (squelchOpen_ && previousDecision_ > 0 && decision <= 0) {
      frame_ = Frame::Receiving;
      frameClock_ = 0;
      nextSampleAt_ = 0.5f * samplesPerBit_;
      bitIndex_ = 0;
      code_ = 0;
    }
  } else {
    frameClock_ += 1;
    if (frameClock_ >= nextSampleAt_) {
      const bool markBit = decision > 0;
      if (bitIndex_ == 0) {
        if (markBit) frame_ = Frame::Idle; // glitch, not a start bit
      } else if (bitIndex_ <= 5) {
        if (markBit) code_ |= static_cast<uint8_t>(1u << (bitIndex_ - 1));
      } else {
        frame_ = Frame::Idle;
        if (markBit) {
          produced = decodeBaudot(code_, ascii);
        } else {
          ++framingErrors_;
        }
      }
      ++bitIndex_;
      nextSampleAt_ += samplesPerBit_;
    }
  }
  previousDecision_ = decision;
  return produced;
}
