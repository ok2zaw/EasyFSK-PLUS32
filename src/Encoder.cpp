#include "Encoder.h"

#include "ConfigStore.h"
#include "EncoderDecoder.h"
#include "McpIo.h"
#include "Pins.h"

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

void encoderTask(void *) {
  EncoderDecoder decoder;
  for (;;) {
    uint16_t levels = 0;
    if (McpIo::readInputs(levels, 5)) {
      const auto ev = decoder.update(millis(), levels & (1u << MCP_ENC_A),
                                     levels & (1u << MCP_ENC_B),
                                     (levels & (1u << MCP_ENC_BTN)) == 0);
      if (ev.steps != 0 || ev.click) {
        portENTER_CRITICAL(&s_mux);
        s_steps += ev.steps;
        if (ev.click) s_clicks++;
        portEXIT_CRITICAL(&s_mux);
      }
      if (ev.longPress) s_toggleWanted = true;
    }
    // The flash write of the config is slow; never inside the poll step.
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
