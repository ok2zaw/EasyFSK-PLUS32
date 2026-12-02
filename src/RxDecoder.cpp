#include "RxDecoder.h"

#include <math.h>

#include "AdcMonitor.h"
#include "Config.h"
#include "ConfigStore.h"
#include "CwDemod.h"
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
  bool cw = false;
  float baud = 0;
  float markHz = 0;
  float spaceHz = 0;
  bool reverse = false;
  float pitchHz = 0;
  float cwWpm = 0;
  bool afc = false;
  bool operator==(const Params &o) const {
    return cw == o.cw && baud == o.baud && markHz == o.markHz && spaceHz == o.spaceHz &&
           reverse == o.reverse && pitchHz == o.pitchHz && cwWpm == o.cwWpm && afc == o.afc;
  }
};

// Filter histories (~8 KB RTTY, ~1 KB CW): static, not on the task stack.
RttyDemod s_rtty;
CwDemod s_cw;
uint16_t s_block[BLOCK];
Params s_params;
volatile bool s_active = false;
volatile bool s_isCw = false;
volatile float s_wpm = 0;
volatile bool s_signal = false;
volatile float s_quality = 0;
volatile uint32_t s_chars = 0;
volatile uint32_t s_lost = 0;

// AFC: offset of the decoder's tones from the configured ones (Hz). Follows
// the FFT tuning measurement while the squelch is open; held when the
// signal goes; cleared by any configuration change.
constexpr float AFC_GAIN = 0.15f;      // per 20 ms step (~0.15 s time constant)
constexpr float AFC_RETUNE_HZ = 1.0f;  // retune the demodulator in 1 Hz steps
volatile float s_afcHz = 0;
float s_afcApplied = 0;

void updateAfc() {
  if (!s_params.afc || !s_active || !s_signal) return;
  float error;
  if (!StatusDisplay::tuningOffset(error)) return;
  // Range: half the shift for RTTY (beyond that the pair would swap), 100 Hz
  // for CW.
  const float limit = s_params.cw ? 100.0f : fabsf(s_params.spaceHz - s_params.markHz) / 2;
  float next = s_afcHz + (error - s_afcHz) * AFC_GAIN;
  next = next > limit ? limit : (next < -limit ? -limit : next);
  s_afcHz = next;
  if (fabsf(next - s_afcApplied) < AFC_RETUNE_HZ) return;
  const bool ok = s_params.cw ? s_cw.retune(s_params.pitchHz + next)
                              : s_rtty.retune(s_params.markHz + next, s_params.spaceHz + next);
  if (ok) s_afcApplied = next;
}

void applyConfig(bool force) {
  const Config cfg = ConfigStore::get();
  Params p;
  p.cw = cfg.rxMonitorMode == RxMonitorMode::Cw;
  p.baud = cfg.baudRate;
  p.markHz = cfg.tci.markHz;
  p.spaceHz = cfg.tci.spaceHz;
  p.reverse = cfg.rxReverse;
  p.pitchHz = cfg.cwPitchHz;
  p.cwWpm = cfg.cwSpeedWpm; // initial guess; the decoder follows the sender
  p.afc = cfg.afc;
  if (!force && p == s_params) return;
  s_params = p;
  bool ok;
  if (p.cw) {
    ok = s_cw.configure(AdcMonitor::AUDIO_TAP_RATE_HZ, p.pitchHz, p.cwWpm);
    if (!ok) Serial.printf("RX decoder: unusable CW pitch %.0f Hz\n", p.pitchHz);
  } else {
    ok = s_rtty.configure(AdcMonitor::AUDIO_TAP_RATE_HZ, p.baud, p.markHz, p.spaceHz, p.reverse);
    if (!ok) {
      Serial.printf("RX decoder: unusable RTTY settings (%.2f Bd, %.0f/%.0f Hz)\n", p.baud,
                    p.markHz, p.spaceHz);
    }
  }
  s_isCw = p.cw;
  s_active = ok;
  s_signal = false;
  s_afcHz = 0; // configure() put the tones back on the configured values
  s_afcApplied = 0;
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
      const bool cw = s_isCw;
      for (uint16_t i = 0; i < n; ++i) {
        char c;
        const bool got = cw ? s_cw.process(s_block[i], c) : s_rtty.process(s_block[i], c);
        if (got && !transmitting) {
          StatusDisplay::appendRxChar(static_cast<uint8_t>(c));
          RxFeed::appendRxText(c);
          s_chars++;
        }
      }
      s_signal = cw ? s_cw.signalPresent() : s_rtty.signalPresent();
      s_quality = cw ? s_cw.quality() : s_rtty.quality();
      s_wpm = cw ? s_cw.wpm() : 0;
    }
    updateAfc();
    if (lost != 0) {
      s_lost += lost;
      // Timing lost; resynchronize. (Text in progress is dropped.)
      if (s_isCw) s_cw.reset(); else s_rtty.reset();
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
uint32_t framingErrors() { return s_isCw ? 0 : s_rtty.framingErrors(); }
bool cwMode() { return s_isCw; }
float wpm() { return s_wpm; }
bool afcEnabled() { return s_params.afc; }
float afcOffsetHz() { return s_afcHz; }

} // namespace RxDecoder
