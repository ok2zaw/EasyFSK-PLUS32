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
#include <freertos/queue.h>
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
bool s_hasMcp = false;
Counters s_totals; // guarded by s_mux
QueueHandle_t s_injectQueue = nullptr;
constexpr int kInjectBatch = 8;

constexpr uint32_t kSaveDelayMs = 400;  // save once the knob rests
constexpr uint32_t kConfigPollMs = 50;  // re-read the config (web changes)

using Values = EncoderControl::Values;
constexpr uint8_t kLiveFields = EncoderControl::kSpeed | EncoderControl::kPcLevel;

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
  v.afc = cfg.afc;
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
  if (dirty & EncoderControl::kAfc) v.afc = pending.afc;
  return v;
}

void fieldsToJson(const Values &v, uint8_t mask, JsonDocument &doc) {
  if (mask & EncoderControl::kSpeed) doc["cwSpeedWpm"] = v.speedWpm;
  if (mask & EncoderControl::kPitch) doc["cwPitchHz"] = v.pitchHz;
  if (mask & EncoderControl::kPcLevel) doc["pcAudioPct"] = v.pcLevelPct;
  if (mask & EncoderControl::kTones) {
    doc["tci"]["markHz"] = v.markHz;
    doc["tci"]["spaceHz"] = v.spaceHz;
  }
  if (mask & EncoderControl::kBaud) doc["baudRate"] = v.baudX100 / 100.0f;
  if (mask & EncoderControl::kRev) doc["rxReverse"] = v.rxReverse;
  if (mask & EncoderControl::kAfc) doc["afc"] = v.afc;
}

// persist = false: live preview while editing (no flash write).
bool apply(const Values &v, uint8_t mask, bool persist) {
  JsonDocument doc;
  fieldsToJson(v, mask, doc);
  JsonDocument errDoc;
  const bool ok = persist
                      ? ConfigStore::applyAndSave(doc.as<JsonVariantConst>(), errDoc.to<JsonObject>())
                      : ConfigStore::applyPreview(doc.as<JsonVariantConst>(), errDoc.to<JsonObject>());
  if (!ok) Serial.printf("Encoder: setting not %s\n", persist ? "saved" : "applied");
  return ok;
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
    // Events: the real knob (when the MCP23017 is there) and the virtual
    // knob in the web interface (inject()); both go through the same logic.
    EncoderDecoder::Events events[1 + kInjectBatch];
    int count = 0;
    if (s_hasMcp && McpIo::readInputs(levels, 5)) {
      events[count++] = decoder.update(now, levels & (1u << MCP_ENC_A),
                                       levels & (1u << MCP_ENC_B),
                                       (levels & (1u << MCP_ENC_BTN)) == 0);
    }
    EncoderDecoder::Events injected;
    // Without the MCP the task just waits for web events (20 ms ticks keep
    // the timeouts and the delayed save running).
    const TickType_t wait = s_hasMcp ? 0 : pdMS_TO_TICKS(20);
    if (xQueueReceive(s_injectQueue, &injected, wait) == pdTRUE) {
      events[count++] = injected;
      while (count < 1 + kInjectBatch && xQueueReceive(s_injectQueue, &injected, 0) == pdTRUE) {
        events[count++] = injected;
      }
    }
    if (count == 0) events[count++] = EncoderDecoder::Events(); // timeouts still run

    for (int i = 0; i < count; ++i) {
      const auto &ev = events[i];
      if (ev.steps != 0 || ev.click || ev.longPress || ev.hold) {
        portENTER_CRITICAL(&s_mux);
        s_steps += ev.steps;
        if (ev.click) s_clicks++;
        s_totals.steps += ev.steps;
        if (ev.click) s_totals.clicks++;
        if (ev.longPress) s_totals.longPresses++;
        if (ev.hold) s_totals.holds++;
        portEXIT_CRITICAL(&s_mux);
      }

      const Values current = merge(stored, pending, dirty);
      const auto out = control.handle(millis(), ev, current);
      // Edited values: preview at once, saved by the confirming press.
      if (out.preview) {
        apply(out.values, out.preview, false);
        stored = merge(stored, out.values, out.preview);
      }
      const uint8_t confirmed = out.save & ~kLiveFields;
      if (confirmed) {
        apply(out.values, confirmed, true);
        stored = merge(stored, out.values, confirmed);
      }
      // Live values (CW speed, PC level): saved once the knob rests.
      const uint8_t live = out.save & kLiveFields;
      if (live) {
        pending = merge(current, out.values, live);
        dirty |= live;
        lastChangeMs = now;
      }
      char label[24];
      control.describe(out.values, label, sizeof(label));
      const bool changed = (out.preview | out.save) != 0;
      if (changed || control.target() != shownTarget || strcmp(label, shownLabel) != 0) {
        shownTarget = control.target();
        strlcpy(shownLabel, label, sizeof(shownLabel));
        StatusDisplay::showEncoder(static_cast<uint8_t>(shownTarget), out.values.speedWpm,
                                   out.values.pitchHz, label, changed);
      }
      if (out.toggleTheme) s_toggleWanted = true;
    }

    // Flash writes are slow: never inside the poll step, and coalesced.
    // The digipot and decoders follow the saved config, so a change takes
    // effect 0.4 s after the knob rests; the TFT shows it at once.
    if (dirty && now - lastChangeMs >= kSaveDelayMs) {
      apply(pending, dirty, true);
      stored = merge(stored, pending, dirty);
      dirty = 0;
    }
    if (s_toggleWanted) {
      s_toggleWanted = false;
      toggleTftTheme();
    }
    if (s_hasMcp) vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
}

} // namespace

bool begin() {
  s_hasMcp = McpIo::ready();
  s_injectQueue = xQueueCreate(16, sizeof(EncoderDecoder::Events));
  if (s_injectQueue == nullptr) return false;
  if (!s_hasMcp) {
    Serial.println(F("Encoder: no MCP23017; virtual knob (web) only"));
  }
  xTaskCreatePinnedToCore(encoderTask, "Encoder", 4096, nullptr, 2, nullptr, 0);
  return s_hasMcp;
}

Counters counters() {
  portENTER_CRITICAL(&s_mux);
  const Counters c = s_totals;
  portEXIT_CRITICAL(&s_mux);
  return c;
}

bool hardwareKnob() { return s_hasMcp; }

bool inject(Action action) {
  if (s_injectQueue == nullptr) return false;
  EncoderDecoder::Events ev;
  switch (action) {
    case Action::Left: ev.steps = -1; break;
    case Action::Right: ev.steps = 1; break;
    case Action::Click: ev.click = true; break;
    case Action::LongPress: ev.longPress = true; break;
    case Action::Hold: ev.hold = true; break;
  }
  return xQueueSend(s_injectQueue, &ev, 0) == pdTRUE;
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
