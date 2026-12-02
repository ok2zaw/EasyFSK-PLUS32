#include "Encoder.h"

#include "ConfigStore.h"
#include "EncoderControl.h"
#include "EncoderDecoder.h"
#include "McpIo.h"
#include "Pins.h"
#include "StatusDisplay.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace Encoder {

namespace {

constexpr uint32_t kPollMs = 1; // plan section 5: 0.5-1 ms; one I2C read ~0.1 ms

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
int32_t s_steps = 0;
uint32_t s_clicks = 0;
volatile bool s_toggleWanted = false;

constexpr uint32_t kSaveDelayMs = 400; // save once the knob rests

void saveValues(bool speed, uint8_t wpm, bool pitch, uint16_t hz, bool level, uint8_t pct) {
  JsonDocument doc;
  if (speed) doc["cwSpeedWpm"] = wpm;
  if (pitch) doc["cwPitchHz"] = hz;
  if (level) doc["pcAudioPct"] = pct;
  JsonDocument errDoc;
  if (!ConfigStore::applyAndSave(doc.as<JsonVariantConst>(), errDoc.to<JsonObject>())) {
    Serial.println(F("Encoder: CW setting not saved"));
  }
}

void encoderTask(void *) {
  EncoderDecoder decoder;
  EncoderControl control;
  // Values edited but not saved yet (fast turning accumulates here).
  bool speedDirty = false, pitchDirty = false, levelDirty = false;
  uint8_t wpm = 0, level = 0;
  uint16_t pitch = 0;
  uint32_t lastChangeMs = 0;
  EncoderControl::Target shownTarget = EncoderControl::Target::None;

  for (;;) {
    uint16_t levels = 0;
    const uint32_t now = millis();
    if (McpIo::readInputs(levels, 5)) {
      const auto ev = decoder.update(now, levels & (1u << MCP_ENC_A), levels & (1u << MCP_ENC_B),
                                     (levels & (1u << MCP_ENC_BTN)) == 0);
      if (ev.steps != 0 || ev.click) {
        portENTER_CRITICAL(&s_mux);
        s_steps += ev.steps;
        if (ev.click) s_clicks++;
        portEXIT_CRITICAL(&s_mux);
      }

      const Config cfg = ConfigStore::get();
      if (!speedDirty) wpm = cfg.cwSpeedWpm;
      if (!pitchDirty) pitch = cfg.cwPitchHz;
      if (!levelDirty) level = cfg.pcAudioPct;
      const auto out =
          control.handle(now, ev, cfg.rxMonitorMode == RxMonitorMode::Cw, wpm, pitch, level);
      if (out.setSpeed) {
        wpm = out.speedWpm;
        speedDirty = true;
      }
      if (out.setPitch) {
        pitch = out.pitchHz;
        pitchDirty = true;
      }
      if (out.setPcLevel) {
        level = out.pcLevelPct;
        levelDirty = true;
      }
      const bool changed = out.setSpeed || out.setPitch || out.setPcLevel;
      if (changed) lastChangeMs = now;
      if (changed || control.target() != shownTarget) {
        shownTarget = control.target();
        StatusDisplay::showEncoder(static_cast<uint8_t>(shownTarget), wpm, pitch, level, changed);
      }
      if (out.toggleTheme) s_toggleWanted = true;
    }

    // Flash writes are slow: never inside the poll step, and coalesced.
    // The digipot follows the saved config (PcAudio), so the PC level is
    // heard 0.4 s after the knob rests; the TFT shows it at once.
    if ((speedDirty || pitchDirty || levelDirty) && now - lastChangeMs >= kSaveDelayMs) {
      saveValues(speedDirty, wpm, pitchDirty, pitch, levelDirty, level);
      speedDirty = pitchDirty = levelDirty = false;
    }
    if (s_toggleWanted) {
      s_toggleWanted = false;
      toggleTftTheme();
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
}

} // namespace

bool begin() {
  if (!McpIo::ready()) {
    Serial.println(F("Encoder: not started (no MCP23017)"));
    return false;
  }
  xTaskCreatePinnedToCore(encoderTask, "Encoder", 4096, nullptr, 2, nullptr, 0);
  return true;
}

int32_t takeSteps() {
  portENTER_CRITICAL(&s_mux);
  const int32_t steps = s_steps;
  s_steps = 0;
  portEXIT_CRITICAL(&s_mux);
  return steps;
}

uint32_t takeClicks() {
  portENTER_CRITICAL(&s_mux);
  const uint32_t clicks = s_clicks;
  s_clicks = 0;
  portEXIT_CRITICAL(&s_mux);
  return clicks;
}

bool toggleTftTheme() {
  JsonDocument doc;
  doc["tftTheme"] = ConfigStore::get().tftLight ? "dark" : "light";
  JsonDocument errDoc;
  const bool ok = ConfigStore::applyAndSave(doc.as<JsonVariantConst>(), errDoc.to<JsonObject>());
  Serial.printf("TFT theme: %s%s\n", doc["tftTheme"].as<const char *>(), ok ? "" : " (not saved)");
  return ok;
}

} // namespace Encoder
