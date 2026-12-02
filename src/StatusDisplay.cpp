#include "StatusDisplay.h"

#include "AdcMonitor.h"
#include "Config.h"
#include "ConfigStore.h"
#include "McpIo.h"
#include "Pins.h"
#include "RxDecoder.h"
#include "RxFeed.h"
#include "TxManager.h"
#include "Version.h"

#include <Adafruit_ST7789.h>
#include <ETH.h>
#include <SPI.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <math.h>
#include <cstring>

// Screen design taken over from the standalone TFT demo (TftSpectrumDemo,
// docs/tft-test.md: dark theme, text layout), fed with real data: the RX
// audio FFT comes from AdcMonitor's decimated GPIO34 tap, status and TX text
// from TxManager, tones/speed from the configuration.

namespace StatusDisplay {

namespace {

// --- Events (producer side: any task; consumer: display task only) --------

enum class EventType : uint8_t { Splash, Status, Header, NewLine, TxChar, RxChar };

struct Event {
  EventType type;
  uint8_t ch;
  bool markHigh;
  uint16_t leadMs;
  uint16_t tailMs;
  char text[32];  // splash firmware version / status / callsign
  char label[8];  // splash callsign / TX source label
};

constexpr UBaseType_t QUEUE_DEPTH = 64;
QueueHandle_t s_queue = nullptr;
volatile uint32_t s_dropped = 0;

void post(const Event &event) {
  if (s_queue == nullptr) return;
  if (xQueueSend(s_queue, &event, 0) != pdTRUE) s_dropped++;
}

void copyText(char *dst, size_t size, const char *src) {
  if (src == nullptr) src = "";
  strncpy(dst, src, size - 1);
  dst[size - 1] = '\0';
}

// --- Panel -----------------------------------------------------------------

// Write-only SPI bus on the global SPI object (VSPI peripheral) with
// GPIO-matrix pins -- the same setup as the verified standalone demo.
SPIClass &s_spi = SPI;

// ST7789::init() calls the virtual begin() with its own default clock;
// override it so the init commands also use the verified 4 MHz.
class Panel : public Adafruit_ST7789 {
 public:
  Panel() : Adafruit_ST7789(&s_spi, TFT_CS_PIN, TFT_DC_PIN, -1) {}
  void begin(uint32_t = 0) override { Adafruit_ST7789::begin(TFT_SPI_HZ); }
};

Panel s_tft;

// --- Geometry (same as the demo's text layout) ---------------------------------

constexpr uint16_t kSamples = 1024;
constexpr float kSampleRate = AdcMonitor::AUDIO_TAP_RATE_HZ;
constexpr float kPi = 3.14159265358979323846f;
constexpr int16_t kLeft = 28;
constexpr int16_t kWidth = 284;
constexpr int16_t kBins = kWidth / 2;
constexpr int16_t kPlotTop = 57;
constexpr int16_t kPlotHeight = 67;
constexpr int16_t kWaterTop = 145;
constexpr int16_t kWaterHeight = 60;
constexpr int16_t kTextTop = 211;
constexpr uint8_t kTextColumns = 23;
constexpr uint32_t kFrameMs = 100; // target; SPI time sets the real rate
constexpr uint32_t kTxTextHoldMs = 5000;

struct Theme {
  uint16_t background, panel, grid, fill, text, muted, mark, space, accent, good;
};
// RGB565. Dark = the demo's night look; light = daylight, dark text on
// white, darker tone colours so they stay readable on a white background.
constexpr Theme kDarkTheme = {0x0000, 0x0842, 0x18C3, 0x0024, 0xBDF7,
                              0x738E, 0x0618, 0xC3C0, 0xB420, 0x05C0};
constexpr Theme kLightTheme = {0xFFFF, 0xEF5D, 0xCE59, 0xDF1F, 0x10A2,
                               0x6B6D, 0x0438, 0xC2A0, 0x9B00, 0x0480};
Theme kTheme = kDarkTheme; // switched by applyTheme()
bool s_light = false;
constexpr uint16_t C_RX = 0x03E0;
constexpr uint16_t C_TX = 0xB800;
constexpr uint16_t C_WARN = 0xFC00;
constexpr uint16_t C_ERR = 0xA014;
constexpr uint16_t C_CLIP = 0xF800;

// --- FFT / waterfall buffers (static: no PSRAM, no framebuffer) ----------------

uint16_t s_raw[kSamples];
float s_real[kSamples];
float s_imag[kSamples];
float s_window[kSamples];
float s_db[kBins];    // latest FFT (waterfall, web)
float s_trace[kBins]; // smoothed copy drawn as the spectrum line
bool s_traceInit = false;
uint8_t s_water[kWaterHeight][kBins];
uint16_t s_palette[256];
uint16_t s_spectrumFill[kPlotHeight];
uint16_t s_spectrumTrace[kPlotHeight];
uint16_t s_pixels[kWidth];
int16_t s_previousY[kWidth];
bool s_verticalGrid[kWidth];
uint16_t s_waterHead = 0;

// --- Display model (display task only) ---------------------------------------

struct Scene {
  bool cw = false;
  float mark = 2125;
  float space = 2295;
  float low = 1500;
  float high = 3000;
};
Scene s_scene;

constexpr const char *kTitle = "EasyFSK PLUS";
char s_speed[20] = "";
volatile uint16_t s_fpsX10 = 0;
uint32_t s_fpsFrames = 0;
uint32_t s_fpsSinceMs = 0;
// Encoder feedback (written by the encoder task; single 8/16/32-bit
// values, read once per frame).
volatile uint8_t s_encTarget = 0;
volatile uint8_t s_encWpm = 0;
volatile uint16_t s_encPitch = 0;
char s_encLabel[16] = "";
portMUX_TYPE s_encMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t s_encChangedMs = 0;
volatile bool s_encFresh = false;
char s_status[12] = "RX";
uint32_t s_errorUntilMs = 0;
char s_txSource[8] = "";
bool s_txMarkHigh = true;
bool s_txActive = false;
uint32_t s_txEndedMs = 0;
uint16_t s_pending = 0;
char s_net[24] = "LAN ...";
uint8_t s_levelPct = 0;
uint32_t s_clipEvents = 0;
uint32_t s_clipUntilMs = 0;
bool s_haveAudio = false;
bool s_tuneValid = false;
float s_tuneHz = 0;
bool s_row3Tx = false; // row 3 currently shows the TX details
bool s_lastSignal = false;

char s_rxText[kTextColumns + 1] = {};
char s_txText[kTextColumns + 1] = {};
uint8_t s_rxCount = 0;
uint8_t s_txCount = 0;
bool s_showingTx = false;

bool s_layoutDirty = true;
bool s_footerDirty = true;
uint32_t s_lastFrameMs = 0;
uint32_t s_lastSlowMs = 0;

float clampFloat(float value, float low, float high) {
  return value < low ? low : (value > high ? high : value);
}

int16_t frequencyX(float hz) {
  return kLeft + static_cast<int16_t>((hz - s_scene.low) * (kWidth - 1) /
                                      (s_scene.high - s_scene.low));
}

bool inPlot(int16_t x) { return x >= kLeft && x < kLeft + kWidth; }

// --- Text lines (same rolling 23-column behaviour as the demo) -------------------

void appendChar(char *line, uint8_t &count, uint8_t ascii) {
  if (ascii == '\r' || ascii == '\n') {
    if (count == 0 || line[count - 1] == ' ') return;
    ascii = ' ';
  }
  if (ascii < 0x20 || ascii > 0x7E) return;
  if (ascii == ' ' && (count == 0 || line[count - 1] == ' ')) return;
  if (count == kTextColumns) {
    memmove(line, line + 1, kTextColumns - 1);
    --count;
  }
  line[count++] = static_cast<char>(ascii);
  line[count] = '\0';
  s_footerDirty = true;
}

// --- Signal processing -------------------------------------------------------------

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

// Spectrum line smoothing (the waterfall keeps the raw frames so CW
// elements stay sharp):
//   - frequency: [1 2 1]/4 across neighbouring bins, in dB,
//   - time: fast attack, slower release (peak-meter style), so a tone
//     appears at once but noise no longer flickers.
constexpr float kTraceAttack = 0.6f;
constexpr float kTraceRelease = 0.2f;

void smoothTrace() {
  for (int16_t x = 0; x < kBins; ++x) {
    const float left = s_db[x > 0 ? x - 1 : x];
    const float right = s_db[x + 1 < kBins ? x + 1 : x];
    const float target = 0.25f * left + 0.5f * s_db[x] + 0.25f * right;
    if (!s_traceInit) {
      s_trace[x] = target;
    } else {
      const float k = target > s_trace[x] ? kTraceAttack : kTraceRelease;
      s_trace[x] += (target - s_trace[x]) * k;
    }
  }
  s_traceInit = true;
}

// Returns false when no fresh audio is available (ADC not running).
bool makeSpectrum() {
  if (!AdcMonitor::copyRecentSamples(s_raw, kSamples)) return false;
  float mean = 0;
  for (uint16_t i = 0; i < kSamples; ++i) mean += s_raw[i];
  mean /= kSamples;
  for (uint16_t i = 0; i < kSamples; ++i) {
    // 12-bit ADC: half range (2048 counts) = 0 dBFS.
    s_real[i] = (s_raw[i] - mean) / 2048.0f * s_window[i];
    s_imag[i] = 0;
  }
  fft();
  for (int16_t x = 0; x < kBins; ++x) {
    const float low = s_scene.low + (s_scene.high - s_scene.low) * x / kBins;
    const float high = s_scene.low + (s_scene.high - s_scene.low) * (x + 1) / kBins;
    int first = static_cast<int>(low * kSamples / kSampleRate + 0.5f);
    int last = static_cast<int>(high * kSamples / kSampleRate + 0.5f);
    if (last <= first) last = first + 1;
    float power = 0;
    for (int bin = first; bin < last && bin < kSamples / 2; ++bin) {
      const float p = s_real[bin] * s_real[bin] + s_imag[bin] * s_imag[bin];
      if (p > power) power = p;
    }
    // Hann coherent-gain correction; amplitude is relative to ADC full scale.
    s_db[x] = clampFloat(
        10.0f * log10f(power * 16.0f / (static_cast<float>(kSamples) * kSamples) + 1.0e-12f),
        -60.0f, 0.0f);
    s_water[s_waterHead][x] = static_cast<uint8_t>((s_db[x] + 60) * 255 / 60);
  }
  s_waterHead = (s_waterHead + 1) % kWaterHeight;
  smoothTrace();
  return true;
}

// Strongest FFT bin within +/-60 Hz of `hz`, refined by parabolic
// interpolation of the log power. Returns the offset in Hz and its power.
float peakOffset(float hz, float &power) {
  const float binHz = kSampleRate / kSamples;
  int first = static_cast<int>((hz - 60) / binHz);
  int last = static_cast<int>((hz + 60) / binHz) + 1;
  if (first < 2) first = 2;
  if (last > kSamples / 2 - 2) last = kSamples / 2 - 2;
  int best = first;
  power = 0;
  for (int k = first; k <= last; ++k) {
    const float p = s_real[k] * s_real[k] + s_imag[k] * s_imag[k];
    if (p > power) {
      power = p;
      best = k;
    }
  }
  auto logPower = [](int k) {
    return logf(s_real[k] * s_real[k] + s_imag[k] * s_imag[k] + 1e-20f);
  };
  const float a = logPower(best - 1), b = logPower(best), c = logPower(best + 1);
  const float denom = a - 2 * b + c;
  const float delta = denom < 0 ? clampFloat(0.5f * (a - c) / denom, -0.5f, 0.5f) : 0;
  return (best + delta) * binHz - hz;
}

// Tuning error from the latest FFT (RTTY: mark and space peaks, CW: the
// pitch peak), only while the decoder squelch is open (otherwise noise
// peaks would be measured).
void updateTuning() {
  if (!RxDecoder::active() || !RxDecoder::signalPresent()) {
    s_tuneValid = false;
    return;
  }
  float markPower = 0, spacePower = 0;
  const float markOffset = peakOffset(s_scene.mark, markPower);
  const float spaceOffset = s_scene.cw ? 0 : peakOffset(s_scene.space, spacePower);
  const float sum = markPower + spacePower;
  if (sum <= 0) return;
  const float offset = (markOffset * markPower + spaceOffset * spacePower) / sum;
  s_tuneHz = s_tuneValid ? s_tuneHz + (offset - s_tuneHz) * 0.3f : offset;
  s_tuneValid = true;
}

void preparePalette() {
  // Night palette of the demo: black -> blue -> green -> yellow. Day
  // palette: white -> light blue -> blue -> violet -> red, so weak noise
  // stays close to the white background.
  static const uint8_t kNight[][3] = {{0, 0, 0}, {0, 0, 45}, {0, 35, 145},
                                      {0, 90, 95}, {0, 150, 35}, {85, 170, 0},
                                      {180, 185, 0}, {220, 205, 0}};
  static const uint8_t kDay[][3] = {{255, 255, 255}, {225, 235, 250}, {170, 200, 240},
                                    {95, 150, 225}, {35, 90, 200}, {40, 40, 165},
                                    {130, 20, 140}, {200, 0, 50}};
  const uint8_t(*night)[3] = s_light ? kDay : kNight;
  for (int i = 0; i < 256; ++i) {
    const int scaled = i * 7;
    const int a = scaled / 255;
    const int b = a < 7 ? a + 1 : a;
    const int fraction = scaled % 255;
    uint8_t channels[3];
    for (int c = 0; c < 3; ++c)
      channels[c] = (night[a][c] * (255 - fraction) + night[b][c] * fraction) / 255;
    s_palette[i] = s_tft.color565(channels[0], channels[1], channels[2]);
  }
  for (int y = 0; y < kPlotHeight; ++y) {
    const uint16_t base = s_palette[255 - y * 205 / (kPlotHeight - 1)];
    const int channels[] = {((base >> 11) & 31) * 255 / 31, ((base >> 5) & 63) * 255 / 63,
                            (base & 31) * 255 / 31};
    uint8_t fill[3], trace[3];
    for (int c = 0; c < 3; ++c) {
      if (s_light) {
        // Pale fill, darker line on the white plot.
        fill[c] = channels[c] + (255 - channels[c]) / 2;
        trace[c] = channels[c] * 2 / 3;
      } else {
        fill[c] = channels[c] * 3 / 4;
        trace[c] = channels[c] > 231 ? 255 : channels[c] + 24;
      }
    }
    s_spectrumFill[y] = s_tft.color565(fill[0], fill[1], fill[2]);
    s_spectrumTrace[y] = s_tft.color565(trace[0], trace[1], trace[2]);
  }
}

// --- Drawing ----------------------------------------------------------------------

void text(int16_t x, int16_t y, uint16_t color, const char *s) {
  s_tft.setTextSize(1);
  s_tft.setTextColor(color, kTheme.background);
  s_tft.setCursor(x, y);
  s_tft.print(s);
}

bool horizontalGrid(int16_t y) {
  return y == 0 || y == (kPlotHeight - 1) / 3 || y == 2 * (kPlotHeight - 1) / 3 ||
         y == kPlotHeight - 1;
}

uint16_t statusColor(const char *status) {
  if (strcmp(status, "TX") == 0) return C_TX;
  if (strcmp(status, "INHIBIT") == 0) return C_WARN;
  if (strcmp(status, "RX") == 0) return C_RX;
  return C_ERR;
}

void drawBadge() {
  const uint16_t color = statusColor(s_status);
  s_tft.fillRoundRect(262, 4, 52, 18, 4, color);
  const int16_t w = static_cast<int16_t>(strlen(s_status) * 6);
  s_tft.setTextSize(1);
  s_tft.setTextColor(ST77XX_WHITE, color);
  s_tft.setCursor(262 + (52 - w) / 2, 9);
  s_tft.print(s_status);
}

void drawTitle() {
  s_tft.setTextSize(2);
  s_tft.setTextColor(kTheme.text, kTheme.background);
  s_tft.setCursor(8, 5);
  s_tft.print(kTitle);
}

void drawLayout() {
  s_tft.fillScreen(kTheme.background);
  drawTitle();
  drawBadge();
  s_tft.drawFastHLine(8, 25, 304, kTheme.grid);
  memset(s_verticalGrid, 0, sizeof(s_verticalGrid));
  for (int i = 0; i < kWidth; ++i) s_previousY[i] = kPlotHeight - 1;
  const int ticks = s_scene.cw ? 4 : 3;
  for (int i = 0; i <= ticks; ++i) {
    const int hz = static_cast<int>(s_scene.low + (s_scene.high - s_scene.low) * i / ticks);
    const int16_t x = frequencyX(hz);
    s_verticalGrid[x - kLeft] = true;
    s_tft.drawFastVLine(x, kPlotTop, kPlotHeight, kTheme.grid);
    s_tft.drawFastVLine(x, kPlotTop + kPlotHeight + 1, 3, kTheme.muted);
    char label[12];
    snprintf(label, sizeof(label), "%d", hz);
    int16_t labelX = x - static_cast<int16_t>(strlen(label)) * 3;
    if (labelX < 0) labelX = 0;
    if (labelX + static_cast<int>(strlen(label)) * 6 > 319) labelX = 319 - strlen(label) * 6;
    text(labelX, 130, kTheme.muted, label);
  }
  text(1, 44, kTheme.muted, "dBFS");
  const char *levels[] = {"  0", "-20", "-40", "-60"};
  for (int i = 0; i < 4; ++i) {
    const int16_t y = kPlotTop + i * (kPlotHeight - 1) / 3;
    s_tft.drawFastHLine(kLeft, y, kWidth, kTheme.grid);
    text(2, y - (i == 0 ? 0 : 3), kTheme.muted, levels[i]);
  }
  text(8, 141, kTheme.muted, "t");
  const int16_t arrowBottom = kWaterTop + kWaterHeight - 7;
  s_tft.drawFastVLine(12, 154, arrowBottom - 154, kTheme.grid);
  s_tft.fillTriangle(9, arrowBottom - 5, 15, arrowBottom - 5, 12, arrowBottom, kTheme.muted);
  s_tft.fillRect(0, kTextTop, 320, 240 - kTextTop, kTheme.panel);
  s_tft.drawFastHLine(8, kTextTop - 1, 304, kTheme.grid);
  s_footerDirty = true;
  s_layoutDirty = false;
}

void drawHeader(uint32_t now) {
  char label[40];
  // Row 0: scene and direction.
  snprintf(label, sizeof(label), "%-10s", s_scene.cw ? (s_txActive ? "CW / TX" : "CW / RX")
                                                     : (s_txActive ? "RTTY / TX" : "RTTY / RX"));
  text(166, 11, s_txActive ? kTheme.space : kTheme.mark, label);

  // Row 30: tones, speed (by mode) and input level.
  // Encoder edits (CW): live values until the config catches up, the
  // edited one in the accent colour.
  const bool encRecent = s_encFresh && now - s_encChangedMs < 3000;
  const bool editPitch = s_scene.cw && s_encTarget == 2;
  const bool editSpeed = (s_scene.cw && s_encTarget == 1 && encRecent) ||
                         (!s_scene.cw && s_encTarget >= 5 && s_encTarget <= 7); // SHIFT/BAUD/REV
  const bool editTones = !s_scene.cw && s_encTarget == 4;   // MARK
  if (s_scene.cw) {
    const int pitch = encRecent && s_encPitch ? s_encPitch : static_cast<int>(s_scene.mark);
    snprintf(label, sizeof(label), "CW %4d", pitch);
    text(8, 30, editPitch ? kTheme.accent : kTheme.mark, label);
    text(60, 30, kTheme.muted, editPitch ? "Hz <>  " : "       ");
  } else {
    snprintf(label, sizeof(label), "M %4d", static_cast<int>(s_scene.mark));
    text(8, 30, editTones ? kTheme.accent : kTheme.mark, label);
    snprintf(label, sizeof(label), "S %4d", static_cast<int>(s_scene.space));
    text(60, 30, editTones ? kTheme.accent : kTheme.space, label);
  }
  if (s_scene.cw) {
    // TX speed from the config, RX speed estimated by the CW decoder.
    const unsigned rx = static_cast<unsigned>(lroundf(RxDecoder::wpm()));
    char tx[8];
    if (encRecent && s_encWpm) {
      snprintf(tx, sizeof(tx), "TX %u", static_cast<unsigned>(s_encWpm));
    } else {
      strlcpy(tx, s_speed, sizeof(tx));
    }
    if (RxDecoder::signalPresent() && rx > 0) {
      snprintf(label, sizeof(label), "%s RX %u WPM      ", tx, rx);
    } else {
      snprintf(label, sizeof(label), "%s WPM            ", tx);
    }
    label[17] = '\0';
  } else {
    snprintf(label, sizeof(label), "%-17s", s_speed);
  }
  text(112, 30, editSpeed ? kTheme.accent : kTheme.text, label);
  const bool clip = static_cast<int32_t>(s_clipUntilMs - now) > 0;
  // IN = ADC peak level (manual trim, nothing in firmware sets it). Same
  // zones as the web meter: up to 70 % fine, 70-90 % high, 90 %+ or clipping
  // too much. Ticks: 5 % (no-signal noise reference) and 70 %.
  const uint16_t levelColor = clip || s_levelPct >= 90 ? C_CLIP
                              : s_levelPct >= 70       ? C_WARN
                                                       : kTheme.mark;
  text(243, 30, clip || s_levelPct >= 70 ? levelColor : kTheme.muted, "IN");
  const int16_t level = static_cast<int16_t>(s_levelPct * 47 / 100);
  s_tft.fillRect(263, 30, level, 7, levelColor);
  s_tft.fillRect(263 + level, 30, 47 - level, 7, kTheme.grid);
  s_tft.drawFastVLine(263 + 2, 30, 7, kTheme.muted);  // 5 %
  s_tft.drawFastVLine(263 + 33, 30, 7, kTheme.muted); // 70 %

  // Row 44: while receiving the RTTY tuning indicator (as in the demo),
  // while transmitting the TX source, polarity and pending buffer. The
  // IP address (or NO AUDIO) stays on the right.
  const bool txRow = s_txActive;
  if (txRow != s_row3Tx) {
    s_tft.fillRect(28, 43, 194, 10, kTheme.background);
    s_row3Tx = txRow;
  }
  if (txRow) {
    snprintf(label, sizeof(label), "TX %-4s", s_txSource);
    text(28, 44, kTheme.space, label);
    const bool cwSource = strcmp(s_txSource, "CWK") == 0;
    text(76, 44, kTheme.muted, cwSource ? "      " : (s_txMarkHigh ? "MARK H" : "MARK L"));
    snprintf(label, sizeof(label), "BUF %3u",
             static_cast<unsigned>(s_pending > 999 ? 999 : s_pending));
    text(124, 44, s_pending ? kTheme.text : kTheme.muted, label);
  } else {
    const int error = static_cast<int>(lroundf(s_tuneHz));
    if (RxDecoder::afcEnabled()) {
      // AFC: the decoder's own offset (held while there is no signal).
      const int afc = static_cast<int>(lroundf(RxDecoder::afcOffsetHz()));
      snprintf(label, sizeof(label), "AFC  %+4d Hz", afc);
      text(28, 44, s_tuneValid ? kTheme.good : kTheme.muted, label);
    } else {
      if (s_tuneValid) {
        snprintf(label, sizeof(label), "TUNE %+4d Hz", error);
      } else {
        snprintf(label, sizeof(label), "TUNE   -- Hz");
      }
      text(28, 44, s_tuneValid && abs(error) <= 10 ? kTheme.good : kTheme.muted, label);
    }
    // Scale: +/-48 px = +/-48 Hz, the decoder's usable range is about +/-40 Hz.
    s_tft.fillRect(105, 43, 110, 9, kTheme.background);
    s_tft.drawFastHLine(108, 47, 104, kTheme.grid);
    s_tft.drawFastVLine(160, 43, 9, kTheme.muted);
    if (s_tuneValid) {
      const int16_t cursor = 160 + static_cast<int16_t>(clampFloat(s_tuneHz, -48, 48));
      s_tft.fillTriangle(cursor - 3, 43, cursor + 3, 43, cursor, 47, kTheme.mark);
    }
  }
  // Right: PC audio level while the knob adjusts it, else IP / NO AUDIO.
  char edit[16];
  portENTER_CRITICAL(&s_encMux);
  strlcpy(edit, s_encLabel, sizeof(edit));
  portEXIT_CRITICAL(&s_encMux);
  if (edit[0] != '\0') {
    // "> ITEM" = menu list (plain), otherwise a value being edited (accent).
    snprintf(label, sizeof(label), "%15s", edit);
    text(314 - 15 * 6, 44, edit[0] == '>' ? kTheme.text : kTheme.accent, label);
  } else {
    snprintf(label, sizeof(label), "%15s", s_haveAudio ? s_net : "NO AUDIO");
    text(314 - 15 * 6, 44, s_haveAudio ? kTheme.muted : C_WARN, label);
  }
}

void drawFooter() {
  const char *line = s_showingTx ? s_txText : s_rxText;
  const uint16_t color = s_showingTx ? kTheme.space : kTheme.mark;
  s_tft.setTextSize(1);
  s_tft.setTextColor(color, kTheme.panel);
  s_tft.setCursor(6, 215);
  s_tft.print(s_showingTx ? "TX" : "RX");
  s_tft.setTextColor(kTheme.muted, kTheme.panel);
  s_tft.setCursor(6, 228);
  // RX: SIG while the decoder squelch is open, -- without a decoder.
  s_tft.print(s_showingTx ? "   "
                          : (!RxDecoder::active() ? "-- " : (RxDecoder::signalPresent() ? "SIG" : "   ")));
  char padded[kTextColumns + 1];
  snprintf(padded, sizeof(padded), "%-23s", line);
  s_tft.setTextSize(2);
  s_tft.setTextColor(kTheme.text, kTheme.panel);
  s_tft.setCursor(30, 219);
  s_tft.print(padded);
  s_footerDirty = false;
}

void drawSpectrum() {
  int16_t oldLeft = s_previousY[0];
  // Two pixels per bin: even columns take the bin value, odd columns the
  // midpoint to the next bin, so the line has no steps.
  auto traceAt = [](int16_t x) {
    const int16_t b = x / 2;
    const float db = (x & 1) && b + 1 < kBins ? 0.5f * (s_trace[b] + s_trace[b + 1]) : s_trace[b];
    return static_cast<int16_t>(-db * (kPlotHeight - 1) / 60 + 0.5f);
  };
  int16_t newLeft = traceAt(0);
  s_tft.startWrite();
  for (int16_t x = 0; x < kWidth; ++x) {
    const int16_t newY = traceAt(x);
    const int16_t oldY = s_previousY[x];
    const int16_t traceTop = newY < newLeft ? newY : newLeft;
    const int16_t traceBottom = newY > newLeft ? newY : newLeft;
    const int16_t oldTop = oldY < oldLeft ? oldY : oldLeft;
    const int16_t oldBottom = oldY > oldLeft ? oldY : oldLeft;
    const int16_t top = traceTop < oldTop ? traceTop : oldTop;
    const int16_t bottom = traceBottom > oldBottom ? traceBottom : oldBottom;
    for (int16_t y = top; y <= bottom; ++y) {
      s_pixels[y - top] =
          y >= traceTop && y <= traceBottom
              ? s_spectrumTrace[y]
              : (y > newY ? s_spectrumFill[y]
                          : (s_verticalGrid[x] || horizontalGrid(y) ? kTheme.grid
                                                                    : kTheme.background));
    }
    s_tft.setAddrWindow(kLeft + x, kPlotTop + top, 1, bottom - top + 1);
    s_tft.writePixels(s_pixels, bottom - top + 1);
    s_previousY[x] = newY;
    oldLeft = oldY;
    newLeft = newY;
  }
  s_tft.endWrite();
  const int16_t markX = frequencyX(s_scene.mark);
  if (inPlot(markX)) s_tft.drawFastVLine(markX, kPlotTop, kPlotHeight, kTheme.mark);
  if (!s_scene.cw) {
    const int16_t spaceX = frequencyX(s_scene.space);
    if (inPlot(spaceX)) s_tft.drawFastVLine(spaceX, kPlotTop, kPlotHeight, kTheme.space);
  }
}

void drawWaterfall() {
  const int16_t markX = frequencyX(s_scene.mark) - kLeft;
  const int16_t spaceX = s_scene.cw ? -1 : frequencyX(s_scene.space) - kLeft;
  s_tft.startWrite();
  s_tft.setAddrWindow(kLeft, kWaterTop, kWidth, kWaterHeight);
  for (int16_t y = 0; y < kWaterHeight; ++y) {
    const int row = (s_waterHead + kWaterHeight - 1 - y) % kWaterHeight;
    for (int16_t x = 0; x < kWidth; ++x) {
      uint16_t color = s_palette[s_water[row][x / 2]];
      if (y % 6 < 2 && x == markX) color = kTheme.mark;
      if (y % 6 < 2 && x == spaceX) color = kTheme.space;
      s_pixels[x] = color;
    }
    s_tft.writePixels(s_pixels, kWidth);
  }
  s_tft.endWrite();
}

void drawSplash(const Event &e) {
  s_tft.fillScreen(kTheme.background);
  s_tft.setTextSize(2);
  s_tft.setTextColor(kTheme.mark, kTheme.background);
  s_tft.setCursor(40, 40);
  s_tft.print(kTitle);
  s_tft.setTextSize(3);
  s_tft.setTextColor(kTheme.text, kTheme.background);
  s_tft.setCursor(40, 70);
  s_tft.print(e.label[0] != '\0' ? e.label : "by QRO.CZ");
  text(40, 120, kTheme.muted, e.text);
  char buf[40];
  s_tft.setTextSize(2);
  s_tft.setTextColor(kTheme.text, kTheme.background);
  snprintf(buf, sizeof(buf), "PTT lead %u ms", static_cast<unsigned>(e.leadMs));
  s_tft.setCursor(40, 150);
  s_tft.print(buf);
  snprintf(buf, sizeof(buf), "PTT tail %u ms", static_cast<unsigned>(e.tailMs));
  s_tft.setCursor(40, 174);
  s_tft.print(buf);
}

// Same frame for the web interface (no second FFT there).
void publishFrame() {
  RxFeed::Spectrum f;
  f.lowHz = static_cast<uint16_t>(s_scene.low);
  f.highHz = static_cast<uint16_t>(s_scene.high);
  f.markHz = static_cast<uint16_t>(s_scene.mark);
  f.spaceHz = s_scene.cw ? 0 : static_cast<uint16_t>(s_scene.space);
  f.cw = s_scene.cw;
  f.decoderActive = RxDecoder::active();
  f.signal = RxDecoder::signalPresent();
  f.quality = RxDecoder::quality();
  f.framingErrors = RxDecoder::framingErrors();
  f.rxWpm = static_cast<uint8_t>(lroundf(RxDecoder::wpm()));
  f.tuneValid = s_tuneValid;
  f.tuneHz = static_cast<int16_t>(lroundf(s_tuneHz));
  f.afc = RxDecoder::afcEnabled();
  f.afcHz = static_cast<int16_t>(lroundf(RxDecoder::afcOffsetHz()));
  static_assert(RxFeed::SPECTRUM_BINS == kBins, "web and TFT use the same bins");
  for (int16_t x = 0; x < kBins; ++x) {
    f.level[x] = static_cast<uint8_t>((s_db[x] + 60) * 255 / 60);
  }
  RxFeed::publishSpectrum(f);
}

// --- Model updates -------------------------------------------------------------------

void setStatus(const char *status) {
  copyText(s_status, sizeof(s_status), status);
  // Error messages are transient; the polled TX state restores the badge.
  s_errorUntilMs = statusColor(s_status) == C_ERR ? millis() + 3000 : 0;
  if (!s_layoutDirty) drawBadge();
}

void handle(const Event &e) {
  switch (e.type) {
    case EventType::Splash:
      drawSplash(e);
      vTaskDelay(pdMS_TO_TICKS(2000)); // only this task waits; setup() goes on
      s_layoutDirty = true;
      break;
    case EventType::Status:
      setStatus(e.text);
      break;
    case EventType::Header:
      copyText(s_txSource, sizeof(s_txSource), e.label);
      s_txMarkHigh = e.markHigh;
      setStatus("TX");
      break;
    case EventType::NewLine:
      appendChar(s_txText, s_txCount, ' ');
      break;
    case EventType::TxChar:
      appendChar(s_txText, s_txCount, e.ch);
      break;
    case EventType::RxChar:
      appendChar(s_rxText, s_rxCount, e.ch);
      break;
  }
}

void applyTheme(bool light) {
  s_light = light;
  kTheme = light ? kLightTheme : kDarkTheme;
  preparePalette();
  s_layoutDirty = true; // full redraw in the new colours
  s_footerDirty = true;
}

void pollConfig() {
  const Config cfg = ConfigStore::get();
  if (cfg.tftLight != s_light) applyTheme(cfg.tftLight);

  Scene scene;
  scene.cw = cfg.rxMonitorMode == RxMonitorMode::Cw;
  if (scene.cw) {
    scene.mark = cfg.cwPitchHz; // CW pitch guide
    scene.space = 0;
    scene.low = scene.mark - 400 < 100 ? 100 : scene.mark - 400;
    scene.high = scene.low + 800;
    snprintf(s_speed, sizeof(s_speed), "TX %u", static_cast<unsigned>(cfg.cwSpeedWpm));
  } else {
    scene.mark = cfg.tci.markHz;
    scene.space = cfg.tci.spaceHz;
    const float center = (scene.mark + scene.space) / 2;
    scene.low = roundf((center - 750) / 100) * 100;
    if (scene.low < 100) scene.low = 100;
    scene.high = scene.low + 1500;
    const int shift = abs(static_cast<int>(scene.space) - static_cast<int>(scene.mark));
    snprintf(s_speed, sizeof(s_speed), "%.2f Bd %d Hz%s", cfg.baudRate, shift,
             cfg.rxReverse ? " REV" : "");
  }
  if (scene.cw != s_scene.cw || scene.mark != s_scene.mark || scene.space != s_scene.space) {
    s_scene = scene;
    memset(s_water, 0, sizeof(s_water));
    s_traceInit = false; // new frequency range: do not blend old bins
    s_layoutDirty = true;
  }
}

void pollNetwork() {
  if (!ETH.linkUp()) {
    copyText(s_net, sizeof(s_net), "LAN down");
    return;
  }
  const IPAddress ip = ETH.localIP();
  if (ip == IPAddress(0, 0, 0, 0)) {
    copyText(s_net, sizeof(s_net), "LAN no IP");
  } else {
    snprintf(s_net, sizeof(s_net), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
  }
}

void pollFast(uint32_t now) {
  const TxManager::Status st = TxManager::getStatus();
  if (st.txActive != s_txActive) {
    s_txActive = st.txActive;
    if (!s_txActive) s_txEndedMs = now;
  }
  s_pending = st.bufferPending;
  const bool showTx = s_txActive || (s_txEndedMs != 0 && now - s_txEndedMs < kTxTextHoldMs);
  if (showTx != s_showingTx) {
    s_showingTx = showTx;
    s_footerDirty = true;
  }
  if (s_errorUntilMs != 0 && static_cast<int32_t>(now - s_errorUntilMs) >= 0) {
    s_errorUntilMs = 0;
    copyText(s_status, sizeof(s_status), st.inhibited ? "INHIBIT" : (st.pttActive ? "TX" : "RX"));
    if (!s_layoutDirty) drawBadge();
  }

  const AdcMonitor::Snapshot snap = AdcMonitor::getSnapshotPeek();
  s_levelPct = snap.valid ? snap.levelPct : 0;
  if (snap.clipEvents != s_clipEvents) {
    s_clipEvents = snap.clipEvents;
    s_clipUntilMs = now + 1000;
  }
}

// --- Panel bring-up and task -------------------------------------------------------------

void resetPanel() {
#ifdef TFT_RST_GPIO
  // Same pulse as Adafruit_SPITFT's own hardware reset used by the demo.
  pinMode(TFT_RST_GPIO, OUTPUT);
  digitalWrite(TFT_RST_GPIO, HIGH);
  delay(100);
  digitalWrite(TFT_RST_GPIO, LOW);
  delay(100);
  digitalWrite(TFT_RST_GPIO, HIGH);
  delay(200);
  return;
#endif
  // TFT RST is on MCP GPA7. Without the MCP, init() still sends SWRESET.
  constexpr uint16_t rst = static_cast<uint16_t>(1u << MCP_TFT_RST);
  if (McpIo::writeOutputs(rst, 0, 100)) {
    delay(100);
    McpIo::writeOutputs(rst, rst, 100);
  } else {
    Serial.println(F("TFT: reset via MCP23017 failed; using software reset"));
  }
  delay(200);
}

void initPanel() {
  s_tft.init(TFT_PANEL_WIDTH, TFT_PANEL_HEIGHT, SPI_MODE3);
  // Same settling sequence as the verified standalone test (docs/tft-test.md).
  s_tft.enableDisplay(false);
  s_tft.enableSleep(false);
  delay(150);
  s_tft.setRotation(TFT_ROTATION);
  s_tft.invertDisplay(TFT_INVERT);
  s_tft.setTextWrap(false);
  s_tft.fillScreen(kTheme.background);
  s_tft.enableDisplay(true);
  delay(150);
}

void displayTask(void *) {
  pollConfig();
  pollNetwork();
  for (;;) {
    Event e;
    // Drain events (from non-blocking producers) before the next frame.
    while (xQueueReceive(s_queue, &e, 0) == pdTRUE) handle(e);

    const uint32_t now = millis();
    if (now - s_lastSlowMs >= 1000) {
      s_lastSlowMs = now;
      pollConfig();
      pollNetwork();
    }
    pollFast(now);
    if (s_layoutDirty) drawLayout();

    if (now - s_lastFrameMs >= kFrameMs) {
      s_lastFrameMs = now;
      s_haveAudio = makeSpectrum();
      if (s_haveAudio) {
        updateTuning();
        publishFrame();
      }
      const bool sig = RxDecoder::signalPresent();
      if (sig != s_lastSignal) {
        s_lastSignal = sig;
        s_footerDirty = true;
      }
      drawHeader(now);
      if (s_haveAudio) {
        drawSpectrum();
        drawWaterfall();
        s_fpsFrames++;
      }
      const uint32_t fpsNow = millis();
      if (fpsNow - s_fpsSinceMs >= 5000) {
        s_fpsX10 = static_cast<uint16_t>(s_fpsFrames * 10000 / (fpsNow - s_fpsSinceMs));
        s_fpsFrames = 0;
        s_fpsSinceMs = fpsNow;
      }
    }
    if (s_footerDirty) drawFooter();

    // Always sleep, even with events waiting: a steady stream of decoded
    // RX characters must not keep this task busy, or IDLE0 never runs and
    // the task watchdog resets the ESP (seen on the bench 2026-12-01).
    // Pending events are drained at the top of the next pass.
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

} // namespace

void begin() {
  if (s_queue != nullptr) return;

  // Panel bring-up runs synchronously here, in the same order as the
  // verified standalone demo: supply settling (750 ms after boot), SPI pins
  // attached (SCK at its idle level) BEFORE the reset pulse, then init().
  // With CS tied to GND the panel sees every SCK edge; attaching SCK after
  // the reset left the panel blank on the bench (2026-12-01).
  const uint32_t up = millis();
  if (up < 750) delay(750 - up);
  // Theme before the first fill, so the splash already uses it.
  s_light = ConfigStore::get().tftLight;
  kTheme = s_light ? kLightTheme : kDarkTheme;
  s_spi.begin(TFT_SCK_PIN, -1, TFT_MOSI_PIN, -1);
  resetPanel();
  initPanel();
  for (uint16_t i = 0; i < kSamples; ++i)
    s_window[i] = 0.5f - 0.5f * cosf(2.0f * kPi * i / (kSamples - 1));
  preparePalette();
  Serial.printf("TFT: ST7789 init done at %lu ms (SCK %d, DIN %d, D/C %d, %lu Hz)\n",
                static_cast<unsigned long>(millis()), TFT_SCK_PIN, TFT_MOSI_PIN, TFT_DC_PIN,
                static_cast<unsigned long>(TFT_SPI_HZ));

  s_queue = xQueueCreate(QUEUE_DEPTH, sizeof(Event));
  if (s_queue == nullptr) {
    Serial.println(F("TFT: event queue allocation failed; display disabled"));
    return;
  }
  // Core 0, priority 1: below TxManager (core 1), the serial pollers and the
  // MCP service task. Drawing and FFT time never affect keying.
  if (xTaskCreatePinnedToCore(displayTask, "Display", 6144, nullptr, 1, nullptr, 0) != pdPASS) {
    Serial.println(F("TFT: display task creation failed; display disabled"));
    vQueueDelete(s_queue);
    s_queue = nullptr;
  }
}

void showSplash(const char *callsign, const char *fwVersion, uint16_t pttLeadMs,
                 uint16_t pttTailMs) {
  Event e{};
  e.type = EventType::Splash;
  copyText(e.text, sizeof(e.text), fwVersion);
  copyText(e.label, sizeof(e.label), callsign);
  e.leadMs = pttLeadMs;
  e.tailMs = pttTailMs;
  post(e);
}

void showEncoder(uint8_t target, uint8_t speedWpm, uint16_t pitchHz, const char *label,
                 bool changed) {
  s_encTarget = target;
  s_encWpm = speedWpm;
  s_encPitch = pitchHz;
  portENTER_CRITICAL(&s_encMux);
  strlcpy(s_encLabel, label != nullptr ? label : "", sizeof(s_encLabel));
  portEXIT_CRITICAL(&s_encMux);
  if (changed) {
    s_encChangedMs = millis();
    s_encFresh = true;
  }
}

void showStatus(const char *status) {
  Event e{};
  e.type = EventType::Status;
  copyText(e.text, sizeof(e.text), status);
  post(e);
}

void refreshLine1(const char *callsign, const char *sourceLabel, bool markHigh) {
  Event e{};
  e.type = EventType::Header;
  copyText(e.text, sizeof(e.text), callsign);
  copyText(e.label, sizeof(e.label), sourceLabel);
  e.markHigh = markHigh;
  post(e);
}

void resetTxLine() {
  Event e{};
  e.type = EventType::NewLine;
  post(e);
}

void appendRxChar(uint8_t asciiByte) {
  Event e{};
  e.type = EventType::RxChar;
  e.ch = asciiByte;
  post(e);
}

void appendTxChar(uint8_t asciiByte) {
  Event e{};
  e.type = EventType::TxChar;
  e.ch = asciiByte;
  post(e);
}

uint32_t droppedEvents() { return s_dropped; }
uint16_t framesPerSecondX10() { return s_fpsX10; }

bool tuningOffset(float &hz) {
  if (!s_tuneValid) return false;
  hz = s_tuneHz;
  return true;
}

} // namespace StatusDisplay
