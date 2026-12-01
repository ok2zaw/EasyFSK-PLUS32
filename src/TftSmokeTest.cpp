// Standalone diagnostic: compiled only by env:impero32_tft_test.
// Wiring, power/backlight notes and serial commands: docs/tft-test.md.
#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_ST7789.h>
#include <esp_system.h>

#include "Pins.h"
#include "TftSpectrumDemo.h"

namespace {

// Dedicated write-only SPI bus. TFT CS is tied to GND, not J1's CS.
constexpr int8_t kSclk = 14; // J1 CLK
constexpr int8_t kMosi = 32; // J1 SDA
constexpr int8_t kDc = 33;   // J1 SCL
constexpr int8_t kReset = 15; // J1 CS
constexpr uint32_t kSpiRates[] = {500000, 1000000, 4000000, 8000000, 16000000};
uint8_t s_rateIndex = 2; // Test 4 MHz, retaining the working SPI mode 3.
uint8_t s_rotation = 1;
uint8_t s_spiMode = SPI_MODE3; // Diagnostic alternate clock polarity/phase.
bool s_inverted = false; // Panel showed a light background for RGB565 black with INVON.
bool s_demo = true;
uint32_t s_frame = 0;
uint32_t s_lastFrameMs = 0;

// ST7789::init() calls the virtual begin() at its own default SPI speed.
// Override it so *initialization commands too* use the selected test speed.
class TestDisplay : public Adafruit_ST7789 {
 public:
  TestDisplay() : Adafruit_ST7789(&SPI, -1, kDc, kReset) {}
  void begin(uint32_t = 0) override {
    Adafruit_ST7789::begin(kSpiRates[s_rateIndex]);
  }
};

TestDisplay display;

void holdOutputsLow() {
  // No TX task, keying timers, I2C, UART2 or Ethernet are started here.
  // Preload output latches before enabling the output drivers.
  // GPIO12: CW output of the 0.1.x wiring this test was built for.
  const uint8_t pins[] = {PTT_PIN, PTT_PA_PIN, KEY_DATA_PIN, 12,
                          ETH_OSC_EN_PIN};
  for (uint8_t pin : pins) {
    digitalWrite(pin, LOW);
    pinMode(pin, OUTPUT);
  }
}

void printSettings() {
  Serial.printf("ST7789 assumed; %dx%d, rotation %u, SPI %lu Hz, mode %u, inversion %s\n",
                display.width(), display.height(), s_rotation,
                static_cast<unsigned long>(kSpiRates[s_rateIndex]),
                s_spiMode == SPI_MODE0 ? 0 : 3, s_inverted ? "on" : "off");
}

void printHelp() {
  Serial.println(F("\nST7789 / J1 standalone test (no controller readback)"));
  Serial.println(F("SCK=14, MOSI=32, D/C=33, RST=15, TFT CS=GND"));
  Serial.println(F("r: rotate  i: inversion  m: SPI mode 0/3"));
  Serial.println(F("s: speed 0.5/1/4/8/16 MHz  c: color test  t: redraw"));
  Serial.println(F("x: reset and reinitialize TFT  ?: help"));
  Serial.println(F("d: FFT demo  v: RTTY/CW  p: pause  a: drift/center"));
  Serial.println(F("+/-: tune guides by 10 Hz  0: reset guides"));
  Serial.println(F("n: dark/light theme  l: text/full layout  b: RX/TX text"));
  Serial.println(F("1: safe 1 MHz  4: test 4 MHz; i changes panel polarity, n changes theme"));
}

void drawPattern() {
  const int16_t w = display.width();
  const int16_t h = display.height();
  display.fillScreen(ST77XX_BLACK);
  display.setTextWrap(false);
  display.drawRect(0, 0, w, h, ST77XX_WHITE);
  display.drawRect(2, 2, w - 4, h - 4, ST77XX_YELLOW);
  display.setTextSize(2);
  display.setTextColor(ST77XX_WHITE);
  display.setCursor(10, 10);
  display.print(F("ST7789 / J1"));
  display.setTextSize(1);
  display.setCursor(10, 35);
  display.printf("%dx%d rot:%u %lukHz mode:%u", w, h, s_rotation,
                 static_cast<unsigned long>(kSpiRates[s_rateIndex] / 1000),
                 s_spiMode == SPI_MODE0 ? 0 : 3);

  const uint16_t colors[] = {ST77XX_RED, ST77XX_GREEN, ST77XX_BLUE,
                            ST77XX_CYAN, ST77XX_MAGENTA, ST77XX_YELLOW};
  const char *labels[] = {"R", "G", "B", "C", "M", "Y"};
  for (int16_t i = 0; i < 6; ++i) {
    const int16_t left = 8 + (w - 16) * i / 6;
    const int16_t right = 8 + (w - 16) * (i + 1) / 6;
    display.fillRect(left, 55, right - left, 35, colors[i]);
    display.setTextColor(ST77XX_WHITE);
    display.setCursor(left + 4, 94);
    display.print(labels[i]);
  }

  // Three smooth ramps expose color order, banding and corrupted pixels.
  for (int16_t x = 0; x < w - 16; ++x) {
    const uint8_t level = static_cast<uint32_t>(x) * 255 / (w - 17);
    display.drawFastVLine(x + 8, 110, 12, display.color565(level, 0, 0));
    display.drawFastVLine(x + 8, 123, 12, display.color565(0, level, 0));
    display.drawFastVLine(x + 8, 136, 12, display.color565(0, 0, level));
  }
  display.setCursor(10, 157);
  display.print(F("r:rotate i:invert c:colors"));
  display.setCursor(10, 169);
  display.print(F("s:speed m:mode t:redraw"));
  display.setCursor(6, h - 12);
  display.print(F("BL"));
  display.setCursor(w - 18, h - 12);
  display.print(F("BR"));
  s_frame = 0;
}

void initializeDisplay() {
  display.init(TFT_TEST_WIDTH, TFT_TEST_HEIGHT, s_spiMode);
  // Extra settling time is a diagnostic for marginal panel startup.
  // Do not change panel-specific voltage/gamma registers speculatively.
  display.enableDisplay(false);
  display.enableSleep(false);
  delay(150);
  display.setRotation(s_rotation);
  display.invertDisplay(s_inverted);
  display.enableDisplay(true);
  delay(150);
  printSettings();
  if (s_demo) TftSpectrumDemo::begin(display);
  else drawPattern();
}

void colorTest() {
  const uint16_t colors[] = {ST77XX_RED, ST77XX_GREEN, ST77XX_BLUE,
                            ST77XX_WHITE, ST77XX_BLACK};
  const char *labels[] = {"RED", "GREEN", "BLUE", "WHITE", "BLACK"};
  for (uint8_t i = 0; i < 5; ++i) {
    const uint32_t started = micros();
    display.fillScreen(colors[i]);
    const uint32_t elapsed = micros() - started;
    display.setCursor(10, 10);
    display.setTextSize(2);
    display.setTextColor(i == 3 ? ST77XX_BLACK : ST77XX_WHITE);
    display.print(labels[i]);
    Serial.printf("%-5s full-screen fill: %lu us\n", labels[i],
                  static_cast<unsigned long>(elapsed));
    delay(600);
  }
  drawPattern();
}

} // namespace

void setup() {
  holdOutputsLow();
  Serial.begin(115200);
  delay(750); // Let the unknown module's supply settle before resetting it.
  Serial.printf("ESP reset reason: %d; uptime: %lu ms\n",
                static_cast<int>(esp_reset_reason()),
                static_cast<unsigned long>(millis()));
  printHelp();
  // Explicit GPIO routing avoids ESP32 default SPI pins used by Ethernet.
  SPI.begin(kSclk, -1, kMosi, -1);
  initializeDisplay();
}

void loop() {
  if (Serial.available() > 0) {
    switch (Serial.read()) {
      case 'r':
        s_demo = false;
        s_rotation = (s_rotation + 1) % 4;
        display.setRotation(s_rotation);
        printSettings();
        drawPattern();
        break;
      case 'i':
        s_inverted = !s_inverted;
        display.invertDisplay(s_inverted);
        printSettings();
        if (s_demo) TftSpectrumDemo::begin(display);
        else drawPattern();
        break;
      case 'm':
        s_spiMode = s_spiMode == SPI_MODE0 ? SPI_MODE3 : SPI_MODE0;
        initializeDisplay();
        break;
      case 's':
        s_rateIndex = (s_rateIndex + 1) % (sizeof(kSpiRates) / sizeof(kSpiRates[0]));
        initializeDisplay();
        break;
      case '1': s_rateIndex = 1; initializeDisplay(); break;
      case '4': s_rateIndex = 2; initializeDisplay(); break;
      case 'c': s_demo = false; colorTest(); break;
      case 'x': initializeDisplay(); break;
      case 't': s_demo = false; drawPattern(); break;
      case 'd':
        s_demo = true;
        s_rotation = 1;
        display.setRotation(s_rotation);
        TftSpectrumDemo::begin(display);
        break;
      case 'v': if (s_demo) TftSpectrumDemo::toggleMode(); break;
      case 'p': if (s_demo) TftSpectrumDemo::togglePause(); break;
      case 'a': if (s_demo) TftSpectrumDemo::toggleDrift(); break;
      case 'n': if (s_demo) TftSpectrumDemo::toggleTheme(); break;
      case 'l': if (s_demo) TftSpectrumDemo::toggleTextLine(); break;
      case 'b': if (s_demo) TftSpectrumDemo::toggleTextSource(); break;
      case '+': if (s_demo) TftSpectrumDemo::adjustTune(10); break;
      case '-': if (s_demo) TftSpectrumDemo::adjustTune(-10); break;
      case '0': if (s_demo) TftSpectrumDemo::resetTune(); break;
      case '?':
        printHelp();
        printSettings();
        if (s_demo) TftSpectrumDemo::printStatus();
        break;
      default: break; // Ignore terminal CR/LF.
    }
  }

  const uint32_t now = millis();
  if (s_demo) {
    TftSpectrumDemo::tick(display);
  } else if (now - s_lastFrameMs >= 100) {
    s_lastFrameMs = now;
    const int16_t w = display.width();
    const int16_t y = display.height() - 52;
    display.fillRect(8, y, w - 16, 32, ST77XX_BLACK);
    display.setTextSize(1);
    display.setTextColor(ST77XX_WHITE);
    display.setCursor(10, y);
    display.printf("Frame: %lu  uptime: %lus", static_cast<unsigned long>(s_frame),
                   static_cast<unsigned long>(now / 1000));
    display.fillRect(8 + s_frame % (w - 40), y + 15, 24, 12, ST77XX_GREEN);
    ++s_frame;
  }
  delay(1);
}
