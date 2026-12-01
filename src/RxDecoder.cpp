#include "RxDecoder.h"

#include "AdcMonitor.h"
#include "Config.h"
#include "ConfigStore.h"
#include "RttyDemod.h"
#include "RxFeed.h"
#include "StatusDisplay.h"
#include "TxManager.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace RxDecoder {

namespace {

constexpr uint16_t BLOCK = 512;      // 51 ms of audio at 10 kHz
constexpr uint32_t PERIOD_MS = 20;
constexpr uint32_t CONFIG_POLL_MS = 1000;

struct Params {
  bool rtty = false;
  float baud = 0;
  float markHz = 0;
  float spaceHz = 0;
  bool reverse = false;
  bool operator==(const Params &o) const {
    return rtty == o.rtty && baud == o.baud && markHz == o.markHz && spaceHz == o.spaceHz &&
           reverse == o.reverse;
  }
};

RttyDemod s_demod; // ~8 KB of filter history: static, not on the task stack
uint16_t s_block[BLOCK];
Params s_params;
volatile bool s_active = false;
volatile bool s_signal = false;
volatile float s_quality = 0;
volatile uint32_t s_chars = 0;
volatile uint32_t s_lost = 0;

void applyConfig(bool force) {
  const Config cfg = ConfigStore::get();
  Params p;
  p.rtty = cfg.rxMonitorMode == RxMonitorMode::Rtty;
  p.baud = cfg.baudRate;
  p.markHz = cfg.tci.markHz;
  p.spaceHz = cfg.tci.spaceHz;
  p.reverse = cfg.rxReverse;
  if (!force && p == s_params) return;
  s_params = p;
  const bool ok = p.rtty && s_demod.configure(AdcMonitor::AUDIO_TAP_RATE_HZ, p.baud,
                                               p.markHz, p.spaceHz, p.reverse);
  if (p.rtty && !ok) {
    Serial.printf("RX decoder: unusable RTTY settings (%.2f Bd, %.0f/%.0f Hz)\n", p.baud,
                  p.markHz, p.spaceHz);
  }
  s_active = ok;
  s_signal = false;
}

void decoderTask(void *) {
  uint32_t cursor = 0;
  uint32_t lastConfigMs = millis();
  applyConfig(true);
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));
    const uint32_t now = millis();
    if (now - lastConfigMs >= CONFIG_POLL_MS) {
      lastConfigMs = now;
      applyConfig(false);
    }

    uint32_t lost = 0;
    uint16_t n;
    while ((n = AdcMonitor::readSamples(cursor, s_block, BLOCK, &lost)) > 0) {
      if (!s_active) continue; // keep the cursor current
      // Our own transmission would only be echoed: decode (to keep the
      // demodulator in step) but do not display.
      const bool transmitting = TxManager::getStatus().txActive;
      for (uint16_t i = 0; i < n; ++i) {
        char c;
        if (s_demod.process(s_block[i], c) && !transmitting) {
          StatusDisplay::appendRxChar(static_cast<uint8_t>(c));
          RxFeed::appendRxText(c);
          s_chars++;
        }
      }
      s_signal = s_demod.signalPresent();
      s_quality = s_demod.quality();
    }
    if (lost != 0) {
      s_lost += lost;
      s_demod.reset(); // timing lost; resynchronize on the next start bit
    }
  }
}

} // namespace

void begin() {
  if (xTaskCreatePinnedToCore(decoderTask, "RxDecoder", 4096, nullptr, 11, nullptr, 0) != pdPASS) {
    Serial.println(F("RX decoder: task creation failed"));
  }
}

bool active() { return s_active; }
bool signalPresent() { return s_active && s_signal; }
float quality() { return s_quality; }
uint32_t decodedChars() { return s_chars; }
uint32_t framingErrors() { return s_demod.framingErrors(); }

} // namespace RxDecoder
