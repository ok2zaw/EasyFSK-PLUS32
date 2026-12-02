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
#include <math.h>
#include <string.h>

namespace Encoder {

namespace {

constexpr uint32_t kPollMs = 1; // plan section 5: 0.5-1 ms; one I2C read ~0.1 ms

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
int32_t s_steps = 0;
uint32_t s_clicks = 0;
volatile bool s_toggleWanted = false;

constexpr uint32_t kSaveDelayMs = 400;  // save once the knob rests
constexpr uint32_t kConfigPollMs = 50;  // re-read the config (web changes)

using Values = EncoderControl::Values;

Values fromConfig(const Config &cfg) {
  Values v;
  v.cw = cfg.rxMonitorMode == RxMonitorMode::Cw;
  v.speedWpm = cfg.cwSpeedWpm;
  v.pitchHz = cfg.cwPitchHz;
  v.pcLevelPct = cfg.pcAudioPct;
  v.markHz = cfg.tci.markHz;
  v.spaceHz = cfg.tci.spaceHz;
  v.baudX100 = static_cast<uint16_t>(lroundf(cfg.baudRate * 100.0f));
  v.rxReverse = cfg.rxReverse;
  return v;
}

// Stored values, with the fields edited but not saved yet taken from
// `pending` (fast turning accumulates there).
Values merge(const Values &stored, const Values &pending, uint8_t dirty) {
  Values v = stored;
  if (dirty & EncoderControl::kSpeed) v.speedWpm = pending.speedWpm;
  if (dirty & EncoderControl::kPitch) v.pitchHz = pending.pitchHz;
  if (dirty & EncoderControl::kPcLevel) v.pcLevelPct = pending.pcLevelPct;
  if (dirty & EncoderControl::kTones) {
    v.markHz = pending.markHz;
    v.spaceHz = pending.spaceHz;
  }
  if (dirty & EncoderControl::kBaud) v.baudX100 = pending.baudX100;
  if (dirty & EncoderControl::kRev) v.rxReverse = pending.rxReverse;
  return v;
}

void save(const Values &v, uint8_t dirty) {
  JsonDocument doc;
  if (dirty & EncoderControl::kSpeed) doc["cwSpeedWpm"] = v.speedWpm;
  if (dirty & EncoderControl::kPitch) doc["cwPitchHz"] = v.pitchHz;
  if (dirty & EncoderControl::kPcLevel) doc["pcAudioPct"] = v.pcLevelPct;
  if (dirty & EncoderControl::kTones) {
    doc["tci"]["markHz"] = v.markHz;
    doc["tci"]["spaceHz"] = v.spaceHz;
  }
  if (dirty & EncoderControl::kBaud) doc["baudRate"] = v.baudX100 / 100.0f;
  if (dirty & EncoderControl::kRev) doc["rxReverse"] = v.rxReverse;
  JsonDocument errDoc;
  if (!ConfigStore::applyAndSave(doc.as<JsonVariantConst>(), errDoc.to<JsonObject>())) {
    Serial.println(F("Encoder: setting not saved"));
  }
}

void encoderTask(void *) {
  EncoderDecoder decoder;
  EncoderControl control;
  Values stored = fromConfig(ConfigStore::get());
  Values pending;
  uint8_t dirty = 0;
  uint32_t lastChangeMs = 0, lastConfigMs = 0;
  EncoderControl::Target shownTarget = EncoderControl::Target::None;
  char shownLabel[24] = "";

  for (;;) {
    uint16_t levels = 0;
    const uint32_t now = millis();
    if (now - lastConfigMs >= kConfigPollMs) {
      lastConfigMs = now;
      stored = fromConfig(ConfigStore::get());
    }
    if (McpIo::readInputs(levels, 5)) {
      const auto ev = decoder.update(now, levels & (1u << MCP_ENC_A), levels & (1u << MCP_ENC_B),
                                     (levels & (1u << MCP_ENC_BTN)) == 0);
      if (ev.steps != 0 || ev.click) {
        portENTER_CRITICAL(&s_mux);
        s_steps += ev.steps;
        if (ev.click) s_clicks++;
        portEXIT_CRITICAL(&s_mux);
      }

      const Values current = merge(stored, pending, dirty);
      const auto out = control.handle(now, ev, current);
      if (out.changed) {
        // `current` already holds the earlier unsaved edits.
        pending = merge(current, out.values, out.changed);
        dirty |= out.changed;
        lastChangeMs = now;
      }
      char label[24];
      EncoderControl::describe(control.target(), out.values, label, sizeof(label));
      if (out.changed || control.target() != shownTarget || strcmp(label, shownLabel) != 0) {
        shownTarget = control.target();
        strlcpy(shownLabel, label, sizeof(shownLabel));
        StatusDisplay::showEncoder(static_cast<uint8_t>(shownTarget), out.values.speedWpm,
                                   out.values.pitchHz, label, out.changed != 0);
      }
      if (out.toggleTheme) s_toggleWanted = true;
    }

    // Flash writes are slow: never inside the poll step, and coalesced.
    // The digipot and decoders follow the saved config, so a change takes
    // effect 0.4 s after the knob rests; the TFT shows it at once.
    if (dirty && now - lastChangeMs >= kSaveDelayMs) {
      save(pending, dirty);
      stored = merge(stored, pending, dirty);
      dirty = 0;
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
