#include "PcAudio.h"

#include "ConfigStore.h"
#include "McpIo.h"
#include "Pins.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace PcAudio {

namespace {

constexpr uint8_t kMaxWiper = 127;
constexpr uint32_t kPollMs = 100;
constexpr uint32_t kRetryMs = 5000;

volatile State s_state = State::Off;

bool writeLevel(uint8_t pct) {
  const uint8_t wiper = wiperFor(pct);
  uint8_t readBack = 0xFF;
  return McpIo::writeDeviceByte(MCP4017_ADDR, wiper) &&
         McpIo::readDeviceByte(MCP4017_ADDR, readBack) && readBack == wiper;
}

void followTask(void *) {
  int applied = -1; // percentage last written successfully
  uint32_t lastTryMs = 0;
  bool first = true;
  bool reportedMissing = false;
  for (;;) {
    const uint8_t want = ConfigStore::get().pcAudioPct;
    const uint32_t now = millis();
    // Ok: write each change at once. Missing: retry every 5 s only.
    const bool due = s_state == State::Ok ? want != applied : (first || now - lastTryMs >= kRetryMs);
    if (due) {
      first = false;
      lastTryMs = now;
      if (writeLevel(want)) {
        if (s_state != State::Ok) Serial.printf("PcAudio: MCP4017 ok, level %u %%\n", want);
        s_state = State::Ok;
        applied = want;
        reportedMissing = false;
      } else {
        s_state = State::Missing;
        applied = -1;
        if (!reportedMissing) {
          Serial.println(F("PcAudio: no MCP4017 at 0x2F (retrying every 5 s)"));
          reportedMissing = true;
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
}

} // namespace

uint8_t wiperFor(uint8_t pct) {
  if (pct > 100) pct = 100;
  const uint8_t w = static_cast<uint8_t>((pct * kMaxWiper + 50) / 100);
  return PC_AUDIO_WIPER_INVERT ? static_cast<uint8_t>(kMaxWiper - w) : w;
}

void begin() {
  if (!McpIo::busReady()) {
    Serial.println(F("PcAudio: not started (no I2C bus)"));
    return;
  }
  s_state = State::Missing; // until the first write is confirmed
  xTaskCreatePinnedToCore(followTask, "PcAudio", 2560, nullptr, 1, nullptr, 0);
}

State state() { return s_state; }

bool readWiper(uint8_t &wiper) { return McpIo::readDeviceByte(MCP4017_ADDR, wiper); }

const char *stateName() {
  switch (s_state) {
    case State::Ok: return "ok";
    case State::Missing: return "missing";
    default: return "off";
  }
}

} // namespace PcAudio
