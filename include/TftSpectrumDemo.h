#pragma once

#include <stdint.h>

class Adafruit_ST7789;

// Real FFT of generated audio; no ADC, receiver, keying or network is used.
namespace TftSpectrumDemo {
void begin(Adafruit_ST7789 &display);
void tick(Adafruit_ST7789 &display);
void toggleMode();
void togglePause();
void toggleDrift();
void toggleTheme();
void toggleTextLine();
void toggleTextSource();
// UI-task API for future decoded/transmitted characters. Disable the demo
// generator before feeding real characters; these calls do not key the radio.
void setDemoText(bool enabled);
void appendRxChar(uint8_t ascii);
void appendTxChar(uint8_t ascii);
void adjustTune(int16_t hz);
void resetTune();
void printStatus();
} // namespace TftSpectrumDemo
