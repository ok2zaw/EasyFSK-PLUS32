#include "ConfigStore.h"
#include "TxManager.h"
#include "FskTimer.h"
#include "TciAfsk.h"
#include "WinkeyEmulator.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace ConfigStore {

namespace {
Config s_cfg;
SemaphoreHandle_t s_mutex = nullptr;
} // namespace

void begin() {
  s_mutex = xSemaphoreCreateMutex();
  configLoad(s_cfg);
}

Config get() {
  Config copy;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  copy = s_cfg;
  xSemaphoreGive(s_mutex);
  return copy;
}

namespace {

bool apply(JsonVariantConst in, JsonObject errors, bool persist) {
  xSemaphoreTake(s_mutex, portMAX_DELAY);

  Config candidate = s_cfg;
  bool valid = configValidate(in, candidate, errors);
  if (!valid) {
    xSemaphoreGive(s_mutex);
    return false;
  }

  if (TxManager::getStatus().txActive) {
    // Same discipline as the AVR original's I2C-off-critical-path rule,
    // extended to flash: a LittleFS write briefly disables interrupts on
    // both ESP32 cores, long enough to matter at 75 baud. Refuse rather
    // than risk glitching an in-progress transmission. Previews are
    // refused too: tones/baud must not change under a running TX.
    errors["_"] = "a transmission is currently active; try again once it ends";
    xSemaphoreGive(s_mutex);
    return false;
  }

  // Persist first so a flash/open/write failure cannot leave the running
  // configuration changed while the reboot-persistent configuration remains
  // old. All live apply functions below are void and cannot fail.
  if (persist && !configSave(candidate)) {
    errors["storage"] = "failed to persist configuration";
    xSemaphoreGive(s_mutex);
    return false;
  }

  s_cfg = candidate;
  TxManager::applyConfig(s_cfg);
  FskTimer::reconfigure(s_cfg.baudRate, s_cfg.markHigh);
  TciAfsk::applyConfig(s_cfg);
  // UART2 baud/framing is an apply-time action gated by the same "not
  // during an active TX" rule as everything else in this function. The
  // FSK/CW keying router is NOT switched here: KeyRouter follows the source
  // of each actual transmission (docs/tft-integration-plan.md, section 4).
  WinkeyEmulator::applyConfig(s_cfg);

  xSemaphoreGive(s_mutex);
  return true;
}

} // namespace

bool applyAndSave(JsonVariantConst in, JsonObject errors) { return apply(in, errors, true); }

bool applyPreview(JsonVariantConst in, JsonObject errors) { return apply(in, errors, false); }

} // namespace ConfigStore
