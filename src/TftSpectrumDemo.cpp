#include "TftSpectrumDemo.h"

#include <Adafruit_ST7789.h>
#include <Arduino.h>
#include <math.h>
#include <string.h>

namespace TftSpectrumDemo {
namespace {

constexpr uint16_t kSamples = 1024;
constexpr float kSampleRate = 10000.0f;
constexpr float kPi = 3.14159265358979323846f;
constexpr int16_t kLeft = 28;
constexpr int16_t kWidth = 284;
constexpr int16_t kBins = kWidth / 2;
constexpr int16_t kPlotTop = 57;
constexpr int16_t kPlotHeight = 67;
constexpr int16_t kWaterTop = 145;
constexpr int16_t kWaterHeight = 76;
constexpr uint8_t kTextColumns = 23;
struct Theme {
  uint16_t background, panel, grid, fill, text, muted, mark, space, accent, good;
};
const Theme kDark = {0x0000, 0x0842, 0x18C3, 0x0024, 0xBDF7,
                     0x738E, 0x0618, 0xC3C0, 0xB420, 0x05C0};
const Theme kLight = {0xF7BE, 0xE73C, 0xCE79, 0xD6FB, 0x1082,
                      0x4A69, 0x0274, 0xA300, 0xFD20, 0x03C0};
const Theme *s_theme = &kDark;
constexpr uint32_t kFrameMs = 100; // Let faster SPI improve the actual refresh rate.

float s_real[kSamples];
float s_imag[kSamples];
float s_window[kSamples];
float s_db[kBins];
uint8_t s_water[kWaterHeight][kBins];
uint16_t s_palette[256];
uint16_t s_spectrumFill[kPlotHeight];
uint16_t s_spectrumTrace[kPlotHeight];
uint16_t s_pixels[kWidth];
int16_t s_previousY[kWidth];
bool s_verticalGrid[kWidth];
uint16_t s_waterHead = 0;
uint32_t s_noise = 0x4F4B325A;
uint32_t s_sampleNumber = 0;
uint32_t s_lastFrameMs = 0;
uint32_t s_lastReportMs = 0;
uint32_t s_renderUs = 0;
uint32_t s_frames = 0;
float s_phaseMark = 0;
float s_phaseSpace = 0;
float s_phaseInterference = 0;
float s_demoSeconds = 0;
float s_offset = 0;
float s_inputPeak = 0;
int16_t s_tune = 0;
bool s_cw = false;
bool s_paused = false;
bool s_drift = true;
bool s_rebuild = true;
bool s_layoutDirty = true;
bool s_headerDirty = false;
bool s_paletteDirty = true;
bool s_footerDirty = true;
bool s_showText = true;
bool s_textTx = false;
bool s_demoText = true;
char s_rxText[kTextColumns + 1] = {};
char s_txText[kTextColumns + 1] = {};
uint8_t s_rxCount = 0;
uint8_t s_txCount = 0;
uint16_t s_textPosition[2] = {};
uint32_t s_lastTextMs = 0;
const char *const kDemoMessages[] = {
    "CQ CQ DE OK2ZAW OK2ZAW K  ",
    "CQ TEST DE OK2ZAW 599 001  "};

int16_t waterHeight() { return s_showText ? 60 : kWaterHeight; }

void appendChar(char *line, uint8_t &count, uint8_t ascii) {
  if (ascii == '\r' || ascii == '\n') {
    if (count == 0 || line[count - 1] == ' ') return;
    ascii = ' ';
  }
  if (ascii < 0x20 || ascii > 0x7E) return;
  if (count == kTextColumns) {
    memmove(line, line + 1, kTextColumns - 1);
    --count;
  }
  line[count++] = static_cast<char>(ascii);
  line[count] = '\0';
  s_footerDirty = true;
}

void advanceDemoText(uint32_t now) {
  if (!s_demoText || now - s_lastTextMs < 160) return;
  uint32_t count = (now - s_lastTextMs) / 160;
  if (count > 8) count = 8;
  s_lastTextMs = now;
  const int source = s_textTx ? 1 : 0;
  const char *message = kDemoMessages[source];
  while (count--) {
    const uint8_t ascii = message[s_textPosition[source]++];
    if (message[s_textPosition[source]] == '\0') s_textPosition[source] = 0;
    if (s_textTx) appendChar(s_txText, s_txCount, ascii);
    else appendChar(s_rxText, s_rxCount, ascii);
  }
}

float bandLow() { return s_cw ? 400.0f : 1500.0f; }
float bandHigh() { return s_cw ? 1200.0f : 3000.0f; }
float targetMark() { return (s_cw ? 700.0f : 2125.0f) + s_tune; }
float targetSpace() { return 2295.0f + s_tune; }

float clampFloat(float value, float low, float high) {
  return value < low ? low : (value > high ? high : value);
}

int16_t frequencyX(float hz) {
  return kLeft + static_cast<int16_t>(
                     (hz - bandLow()) * (kWidth - 1) / (bandHigh() - bandLow()));
}

float nextNoise() {
  s_noise ^= s_noise << 13;
  s_noise ^= s_noise >> 17;
  s_noise ^= s_noise << 5;
  return static_cast<float>(s_noise & 0xFFFF) / 32767.5f - 1.0f;
}

float oscillator(float &phase, float frequency) {
  const float sample = sinf(phase);
  phase += 2.0f * kPi * frequency / kSampleRate;
  if (phase >= 2.0f * kPi) phase -= 2.0f * kPi;
  return sample;
}

void fft() {
  // In-place radix-2 complex FFT. Imaginary input is zero for real audio.
  for (uint16_t i = 1, j = 0; i < kSamples; ++i) {
    uint16_t bit = kSamples >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      const float real = s_real[i];
      const float imag = s_imag[i];
      s_real[i] = s_real[j];
      s_imag[i] = s_imag[j];
      s_real[j] = real;
      s_imag[j] = imag;
    }
  }
  for (uint16_t length = 2; length <= kSamples; length <<= 1) {
    const float angle = -2.0f * kPi / length;
    const float stepReal = cosf(angle);
    const float stepImag = sinf(angle);
    for (uint16_t base = 0; base < kSamples; base += length) {
      float wr = 1;
      float wi = 0;
      for (uint16_t j = 0; j < length / 2; ++j) {
        const uint16_t a = base + j;
        const uint16_t b = a + length / 2;
        const float tr = wr * s_real[b] - wi * s_imag[b];
        const float ti = wr * s_imag[b] + wi * s_real[b];
        s_real[b] = s_real[a] - tr;
        s_imag[b] = s_imag[a] - ti;
        s_real[a] += tr;
        s_imag[a] += ti;
        const float nextWr = wr * stepReal - wi * stepImag;
        wi = wr * stepImag + wi * stepReal;
        wr = nextWr;
      }
    }
  }
}

void makeSpectrum(float seconds) {
  // Cyclic tuning error makes the alignment with fixed guides visible.
  s_offset = s_drift ? (s_cw ? 60.0f : 110.0f) * sinf(seconds * 0.22f) : 0;
  const float mark = (s_cw ? 700.0f : 2125.0f) + s_offset;
  const float space = 2295.0f + s_offset;
  float mean = 0;
  s_inputPeak = 0;
  for (uint16_t i = 0; i < kSamples; ++i, ++s_sampleNumber) {
    // 45.45-baud test pattern; CW uses a synthetic dot/dash envelope.
    const uint32_t bit = (s_sampleNumber / 220) % 8;
    const bool markOn = (0xB2U >> bit) & 1U;
    const bool cwOn = (s_sampleNumber / 800) % 4 != 3;
    const float m = oscillator(s_phaseMark, mark);
    const float sp = oscillator(s_phaseSpace, space);
    const float interference = oscillator(s_phaseInterference, s_cw ? 1030 : 2700);
    const float tone = s_cw ? (cwOn ? m : 0) : (markOn ? m : sp);
    const float sample = 0.64f * tone + 0.035f * interference + 0.04f * nextNoise();
    s_real[i] = sample;
    mean += sample;
    if (fabsf(sample) > s_inputPeak) s_inputPeak = fabsf(sample);
  }
  mean /= kSamples;
  for (uint16_t i = 0; i < kSamples; ++i) {
    s_real[i] = (s_real[i] - mean) * s_window[i];
    s_imag[i] = 0;
  }
  fft();
  for (int16_t x = 0; x < kBins; ++x) {
    const float low = bandLow() + (bandHigh() - bandLow()) * x / kBins;
    const float high = bandLow() + (bandHigh() - bandLow()) * (x + 1) / kBins;
    int first = static_cast<int>(low * kSamples / kSampleRate + 0.5f);
    int last = static_cast<int>(high * kSamples / kSampleRate + 0.5f);
    if (last <= first) last = first + 1;
    float power = 0;
    for (int bin = first; bin < last && bin < kSamples / 2; ++bin) {
      const float p = s_real[bin] * s_real[bin] + s_imag[bin] * s_imag[bin];
      if (p > power) power = p;
    }
    // Hann coherent-gain correction; amplitude is relative to full scale.
    s_db[x] = clampFloat(10.0f * log10f(power * 16.0f / (kSamples * kSamples) +
                                      1.0e-12f), -60.0f, 0.0f);
    s_water[s_waterHead][x] = static_cast<uint8_t>((s_db[x] + 60) * 255 / 60);
  }
  s_waterHead = (s_waterHead + 1) % kWaterHeight;
}

void prepareHistory() {
  s_waterHead = 0;
  memset(s_water, 0, sizeof(s_water));
  // Populate history from the same FFT pipeline so the first view is useful.
  for (int row = 0; row < kWaterHeight; ++row) {
    makeSpectrum(s_demoSeconds - (kWaterHeight - 1 - row) * kFrameMs / 1000.0f);
    delay(1);
  }
  s_rebuild = false;
}

void preparePalette(Adafruit_ST7789 &d) {
  // Signal intensity: blue -> green -> yellow in both themes.
  const uint8_t day[][3] = {{3, 7, 18}, {0, 15, 105}, {0, 70, 220},
                            {0, 135, 130}, {0, 205, 55}, {125, 225, 0},
                            {230, 230, 0}, {255, 240, 0}};
  const uint8_t night[][3] = {{0, 0, 0}, {0, 0, 45}, {0, 35, 145},
                              {0, 90, 95}, {0, 150, 35}, {85, 170, 0},
                              {180, 185, 0}, {220, 205, 0}};
  const uint8_t (*rgb)[3] = s_theme == &kDark ? night : day;
  for (int i = 0; i < 256; ++i) {
    const int scaled = i * 7;
    const int a = scaled / 255;
    const int b = a < 7 ? a + 1 : a;
    const int fraction = scaled % 255;
    uint8_t channels[3];
    for (int c = 0; c < 3; ++c)
      channels[c] = (rgb[a][c] * (255 - fraction) + rgb[b][c] * fraction) / 255;
    s_palette[i] = d.color565(channels[0], channels[1], channels[2]);
  }
  // Height represents dBFS, so a fixed gradient also supports partial redraw.
  for (int y = 0; y < kPlotHeight; ++y) {
    const uint16_t base = s_palette[255 - y * 205 / (kPlotHeight - 1)];
    const int channels[] = {((base >> 11) & 31) * 255 / 31,
                            ((base >> 5) & 63) * 255 / 63,
                            (base & 31) * 255 / 31};
    uint8_t fill[3], trace[3];
    for (int c = 0; c < 3; ++c) {
      if (s_theme == &kDark) {
        fill[c] = channels[c] * 3 / 4;
        trace[c] = channels[c] > 231 ? 255 : channels[c] + 24;
      } else {
        fill[c] = (channels[c] * 3 + 255 * 2) / 5;
        trace[c] = channels[c] * 3 / 4;
      }
    }
    s_spectrumFill[y] = d.color565(fill[0], fill[1], fill[2]);
    s_spectrumTrace[y] = d.color565(trace[0], trace[1], trace[2]);
  }
  s_paletteDirty = false;
}

void text(Adafruit_ST7789 &d, int16_t x, int16_t y, uint16_t color, const char *s) {
  d.setTextSize(1);
  d.setTextColor(color, s_theme->background);
  d.setCursor(x, y);
  d.print(s);
}

bool horizontalGrid(int16_t y) {
  return y == 0 || y == (kPlotHeight - 1) / 3 ||
         y == 2 * (kPlotHeight - 1) / 3 || y == kPlotHeight - 1;
}

void drawLayout(Adafruit_ST7789 &d) {
  d.fillScreen(s_theme->background);
  d.setTextWrap(false);
  d.setTextSize(2);
  d.setTextColor(s_theme->text, s_theme->background);
  d.setCursor(8, 5);
  d.print("EasyFSK");
  text(d, 124, 11, s_theme->mark,
       s_cw ? (s_textTx ? "CW / TX" : "CW / RX") :
              (s_textTx ? "RTTY / TX" : "RTTY / RX"));
  d.fillRoundRect(273, 4, 40, 18, 4, s_theme->accent);
  d.setTextSize(1);
  d.setTextColor(ST77XX_BLACK, s_theme->accent);
  d.setCursor(281, 9);
  d.print("DEMO");
  d.drawFastHLine(8, 25, 304, s_theme->grid);
  memset(s_verticalGrid, 0, sizeof(s_verticalGrid));
  for (int i = 0; i < kWidth; ++i) s_previousY[i] = kPlotHeight - 1;
  const int ticks = s_cw ? 4 : 3;
  for (int i = 0; i <= ticks; ++i) {
    const int hz = static_cast<int>(bandLow() + (bandHigh() - bandLow()) * i / ticks);
    const int16_t x = frequencyX(hz);
    s_verticalGrid[x - kLeft] = true;
    d.drawFastVLine(x, kPlotTop, kPlotHeight, s_theme->grid);
    d.drawFastVLine(x, kPlotTop + kPlotHeight + 1, 3, s_theme->muted);
    char label[12];
    snprintf(label, sizeof(label), "%d", hz);
    int16_t labelX = x - static_cast<int16_t>(strlen(label)) * 3;
    if (labelX < 0) labelX = 0;
    if (labelX + static_cast<int>(strlen(label)) * 6 > 319)
      labelX = 319 - strlen(label) * 6;
    text(d, labelX, 130, s_theme->muted, label);
  }
  text(d, 1, 44, s_theme->muted, "dBFS");
  const char *levels[] = {"  0", "-20", "-40", "-60"};
  for (int i = 0; i < 4; ++i) {
    const int16_t y = kPlotTop + i * (kPlotHeight - 1) / 3;
    d.drawFastHLine(kLeft, y, kWidth, s_theme->grid);
    text(d, 2, y - (i == 0 ? 0 : 3), s_theme->muted, levels[i]);
  }
  text(d, 8, 141, s_theme->muted, "t");
  const int16_t arrowBottom = kWaterTop + waterHeight() - 7;
  d.drawFastVLine(12, 154, arrowBottom - 154, s_theme->grid);
  d.fillTriangle(9, arrowBottom - 5, 15, arrowBottom - 5, 12, arrowBottom, s_theme->muted);
  if (s_showText) {
    d.fillRect(0, 211, 320, 29, s_theme->panel);
    d.drawFastHLine(8, 210, 304, s_theme->grid);
  } else {
    d.drawFastHLine(8, 224, 304, s_theme->grid);
  }
  s_footerDirty = true;
  s_layoutDirty = false;
}

void drawHeader(Adafruit_ST7789 &d) {
  char label[40];
  text(d, 124, 11, s_theme->mark,
       s_cw ? (s_textTx ? "CW / TX  " : "CW / RX  ") :
              (s_textTx ? "RTTY / TX" : "RTTY / RX"));
  snprintf(label, sizeof(label), "M %4d", static_cast<int>(targetMark()));
  text(d, 8, 30, s_theme->mark, label);
  if (s_cw) {
    text(d, 84, 30, s_theme->muted, "CW PITCH ");
    text(d, 162, 30, s_theme->muted, "        ");
  } else {
    snprintf(label, sizeof(label), "S %4d", static_cast<int>(targetSpace()));
    text(d, 84, 30, s_theme->space, label);
    text(d, 162, 30, s_theme->muted, "170 Hz");
  }
  text(d, 243, 30, s_theme->muted, "IN");
  const int16_t level = static_cast<int16_t>(clampFloat(s_inputPeak, 0, 1) * 47);
  d.fillRect(263, 30, level, 7, s_theme->mark);
  d.fillRect(263 + level, 30, 47 - level, 7, s_theme->grid);
  const int error = static_cast<int>(s_offset) - s_tune;
  snprintf(label, sizeof(label), "TUNE %+4d Hz ", error);
  text(d, 28, 44, abs(error) <= 10 ? s_theme->good : s_theme->muted, label);
  d.fillRect(117, 43, 115, 9, s_theme->background);
  d.drawFastHLine(120, 47, 109, s_theme->grid);
  d.drawFastVLine(174, 43, 9, s_theme->muted);
  const int16_t cursor = 174 + static_cast<int16_t>(clampFloat(error / 3.0f, -52, 52));
  d.fillTriangle(cursor - 3, 43, cursor + 3, 43, cursor, 47, s_theme->mark);
  text(d, 243, 44, s_theme->muted, s_paused ? "PAUSED    " : (s_drift ? "DRIFT     " : "CENTERED  "));
}

void drawFooter(Adafruit_ST7789 &d) {
  if (s_showText) {
    const uint16_t color = s_textTx ? s_theme->space : s_theme->mark;
    d.setTextSize(1);
    d.setTextColor(color, s_theme->panel);
    d.setCursor(6, 215);
    d.print(s_textTx ? "TX" : "RX");
    d.setTextColor(s_theme->muted, s_theme->panel);
    d.setCursor(6, 228);
    d.print(s_demoText ? "SIM" : "   ");
    char line[kTextColumns + 1];
    snprintf(line, sizeof(line), "%-23s", s_textTx ? s_txText : s_rxText);
    d.setTextSize(2);
    d.setTextColor(s_theme->text, s_theme->panel);
    d.setCursor(30, 219);
    d.print(line);
  } else {
    text(d, 8, 230, s_theme->accent, "SIMULATED AUDIO");
    char label[30];
    snprintf(label, sizeof(label), "%s  %4lu ms ", s_cw ? "CW  " : "RTTY",
             static_cast<unsigned long>(s_renderUs / 1000));
    text(d, 202, 230, s_theme->muted, label);
  }
  s_footerDirty = false;
}

void drawSpectrum(Adafruit_ST7789 &d) {
  int16_t oldLeft = s_previousY[0];
  int16_t newLeft = static_cast<int16_t>(-s_db[0] * (kPlotHeight - 1) / 60);
  d.startWrite();
  for (int16_t x = 0; x < kWidth; ++x) {
    const int16_t newY = static_cast<int16_t>(-s_db[x / 2] * (kPlotHeight - 1) / 60);
    const int16_t oldY = s_previousY[x];
    const int16_t traceTop = newY < newLeft ? newY : newLeft;
    const int16_t traceBottom = newY > newLeft ? newY : newLeft;
    const int16_t oldTop = oldY < oldLeft ? oldY : oldLeft;
    const int16_t oldBottom = oldY > oldLeft ? oldY : oldLeft;
    const int16_t top = traceTop < oldTop ? traceTop : oldTop;
    const int16_t bottom = traceBottom > oldBottom ? traceBottom : oldBottom;
    for (int16_t y = top; y <= bottom; ++y) {
      s_pixels[y - top] = y >= traceTop && y <= traceBottom ? s_spectrumTrace[y] :
          (y > newY ? s_spectrumFill[y] : (s_verticalGrid[x] || horizontalGrid(y) ? s_theme->grid : s_theme->background));
    }
    d.setAddrWindow(kLeft + x, kPlotTop + top, 1, bottom - top + 1);
    d.writePixels(s_pixels, bottom - top + 1);
    s_previousY[x] = newY;
    oldLeft = oldY;
    newLeft = newY;
  }
  d.endWrite();
  const int16_t markX = frequencyX(targetMark());
  d.drawFastVLine(markX, kPlotTop, kPlotHeight, s_theme->mark);
  if (!s_cw) d.drawFastVLine(frequencyX(targetSpace()), kPlotTop, kPlotHeight, s_theme->space);
}

void drawWaterfall(Adafruit_ST7789 &d) {
  const int16_t markX = frequencyX(targetMark()) - kLeft;
  const int16_t spaceX = s_cw ? -1 : frequencyX(targetSpace()) - kLeft;
  // Indexed ring buffer saves RAM; transmit only this rectangle, not a frame.
  d.startWrite();
  d.setAddrWindow(kLeft, kWaterTop, kWidth, waterHeight());
  for (int16_t y = 0; y < waterHeight(); ++y) {
    const int row = (s_waterHead + kWaterHeight - 1 - y) % kWaterHeight;
    for (int16_t x = 0; x < kWidth; ++x) {
      uint16_t color = s_palette[s_water[row][x / 2]];
      if (y % 6 < 2 && x == markX) color = s_theme->mark;
      if (y % 6 < 2 && x == spaceX) color = s_theme->space;
      s_pixels[x] = color;
    }
    d.writePixels(s_pixels, kWidth);
  }
  d.endWrite();
}

} // namespace

void printStatus() {
  Serial.printf("FFT DEMO: synthetic %s, N=%u, Fs=10000 Hz, bin=9.77 Hz, "
                "tune=%d Hz, drift=%s, paused=%s, render=%lu us, frames=%lu, "
                "theme=%s, layout=%s, text=%s, palette=blue-green-yellow, bg=%04X\n",
                s_cw ? "CW" : "RTTY", kSamples, s_tune,
                s_drift ? "on" : "off", s_paused ? "yes" : "no",
                static_cast<unsigned long>(s_renderUs), static_cast<unsigned long>(s_frames),
                s_theme == &kDark ? "dark" : "light", s_showText ? "text" : "full",
                s_textTx ? "TX" : "RX", s_theme->background);
}

void begin(Adafruit_ST7789 &display) {
  for (uint16_t i = 0; i < kSamples; ++i)
    s_window[i] = 0.5f - 0.5f * cosf(2.0f * kPi * i / (kSamples - 1));
  preparePalette(display);
  s_rebuild = true;
  s_layoutDirty = true;
  s_headerDirty = false;
  s_paused = false;
  s_lastFrameMs = millis();
  s_lastTextMs = s_lastFrameMs;
  if (s_demoText) {
    for (int i = 0; i < 2; ++i) {
      uint8_t &count = i == 0 ? s_rxCount : s_txCount;
      char *line = i == 0 ? s_rxText : s_txText;
      if (count != 0) continue;
      for (int col = 0; col < kTextColumns; ++col) {
        appendChar(line, count, kDemoMessages[i][s_textPosition[i]++]);
        if (kDemoMessages[i][s_textPosition[i]] == '\0') s_textPosition[i] = 0;
      }
    }
  }
  printStatus();
  tick(display);
}

void tick(Adafruit_ST7789 &d) {
  if (d.width() != 320 || d.height() != 240) return;
  const uint32_t now = millis();
  if (s_paletteDirty) preparePalette(d);
  if (s_headerDirty && !s_rebuild && !s_layoutDirty) {
    drawHeader(d);
    s_headerDirty = false;
  }
  if (s_footerDirty && !s_rebuild && !s_layoutDirty) drawFooter(d);
  if (s_paused && !s_rebuild && !s_layoutDirty) {
    s_lastFrameMs = now;
    s_lastTextMs = now;
    return;
  }
  if (!s_rebuild && !s_layoutDirty && now - s_lastFrameMs < kFrameMs) return;
  if (!s_paused) {
    s_demoSeconds += (now - s_lastFrameMs) / 1000.0f;
    advanceDemoText(now);
  }
  s_lastFrameMs = now;
  const uint32_t started = micros();
  if (s_rebuild) prepareHistory();
  else if (!s_paused) makeSpectrum(s_demoSeconds);
  if (s_layoutDirty) drawLayout(d);
  drawHeader(d);
  s_headerDirty = false;
  drawSpectrum(d);
  drawWaterfall(d);
  if (s_footerDirty || !s_showText) drawFooter(d);
  s_renderUs = micros() - started;
  ++s_frames;
  if (now - s_lastReportMs >= 5000) {
    s_lastReportMs = now;
    printStatus();
  }
}

void toggleMode() {
  s_cw = !s_cw;
  s_tune = 0;
  s_rebuild = s_layoutDirty = true;
}

void togglePause() { s_paused = !s_paused; s_headerDirty = true; }
void toggleDrift() { s_drift = !s_drift; s_headerDirty = true; }
void toggleTheme() {
  s_theme = s_theme == &kDark ? &kLight : &kDark;
  s_paletteDirty = s_layoutDirty = true;
}
void toggleTextLine() { s_showText = !s_showText; s_layoutDirty = true; }
void toggleTextSource() {
  s_textTx = !s_textTx;
  s_headerDirty = s_footerDirty = true;
  s_lastTextMs = millis();
}
void setDemoText(bool enabled) { s_demoText = enabled; s_footerDirty = true; }
void appendRxChar(uint8_t ascii) { appendChar(s_rxText, s_rxCount, ascii); }
void appendTxChar(uint8_t ascii) { appendChar(s_txText, s_txCount, ascii); }
void adjustTune(int16_t hz) {
  s_tune = static_cast<int16_t>(clampFloat(s_tune + hz, -200, 200));
  s_layoutDirty = true;
}
void resetTune() { s_tune = 0; s_layoutDirty = true; }

} // namespace TftSpectrumDemo
