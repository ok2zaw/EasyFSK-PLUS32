#include "McpIo.h"
#include "Pins.h"

#include <Arduino.h>
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

namespace McpIo {

namespace {

// Register addresses with IOCON.BANK = 0 (power-on default): A/B pairs are
// adjacent, and sequential mode lets one transaction cover both ports.
constexpr uint8_t REG_IODIRA = 0x00;
constexpr uint8_t REG_GPPUA = 0x0C;
constexpr uint8_t REG_GPIOA = 0x12;
constexpr uint8_t REG_OLATA = 0x14;

constexpr uint16_t pinBit(uint8_t pin) { return static_cast<uint16_t>(1u << pin); }

// Direction: 1 = input. Outputs are the LEDs, TFT reset and the two routing
// lines; unused GPB2-7 stay inputs with pull-ups so they never float.
constexpr uint16_t OUTPUT_MASK = pinBit(MCP_LED_RX) | pinBit(MCP_LED_SEL_RX) | pinBit(MCP_LED_SEL_TX) |
                                 pinBit(MCP_LED_SEL_CW) | pinBit(MCP_TFT_RST) | pinBit(MCP_KEY_SEL) |
                                 pinBit(MCP_KEY_EN);
constexpr uint16_t IODIR_VALUE = static_cast<uint16_t>(~OUTPUT_MASK);
constexpr uint16_t GPPU_VALUE = IODIR_VALUE;

// Safe power-on output state: router disabled, FSK selected, TFT out of
// reset (it is reset explicitly by StatusDisplay), RX LED lit, select LEDs off.
constexpr uint16_t OLAT_INITIAL = pinBit(MCP_TFT_RST) | pinBit(MCP_LED_RX);

constexpr uint32_t SERVICE_PERIOD_MS = 10;

SemaphoreHandle_t s_mutex = nullptr;
bool s_ready = false;
bool s_busUp = false; // Wire started (independent of the MCP answering)
uint16_t s_olat = OLAT_INITIAL; // guarded by s_mutex
uint32_t s_errors = 0;

portMUX_TYPE s_deferredMux = portMUX_INITIALIZER_UNLOCKED;
uint16_t s_deferredMask = 0;
uint16_t s_deferredValues = 0;

bool writePair(uint8_t reg, uint16_t value) {
  Wire.beginTransmission(MCP23017_ADDR);
  Wire.write(reg);
  Wire.write(static_cast<uint8_t>(value & 0xFF));
  Wire.write(static_cast<uint8_t>(value >> 8));
  return Wire.endTransmission() == 0;
}

bool readPair(uint8_t reg, uint16_t &value) {
  Wire.beginTransmission(MCP23017_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom(static_cast<uint8_t>(MCP23017_ADDR), static_cast<uint8_t>(2)) != 2) {
    return false;
  }
  const uint8_t lo = Wire.read();
  const uint8_t hi = Wire.read();
  value = static_cast<uint16_t>(lo | (hi << 8));
  return true;
}

// Latches first, then direction: a pin never becomes an output at a stale
// level. Called at start-up and again if a read-back shows the MCP was reset.
bool configureLocked() {
  return writePair(REG_OLATA, s_olat) && writePair(REG_GPPUA, GPPU_VALUE) &&
         writePair(REG_IODIRA, IODIR_VALUE);
}

bool verifyLocked() {
  uint16_t iodir = 0;
  uint16_t olat = 0;
  if (!readPair(REG_IODIRA, iodir) || !readPair(REG_OLATA, olat)) return false;
  return iodir == IODIR_VALUE && (olat & OUTPUT_MASK) == (s_olat & OUTPUT_MASK);
}

bool applyLocked(uint16_t newOlat) {
  s_olat = newOlat;
  if (writePair(REG_OLATA, s_olat) && verifyLocked()) return true;
  // Unexpected register contents usually mean the expander was reset
  // (all pins inputs, router held off by its pull-downs). Restore once.
  if (configureLocked() && verifyLocked()) return true;
  s_errors++;
  return false;
}

void serviceTask(void *) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(SERVICE_PERIOD_MS));
    portENTER_CRITICAL(&s_deferredMux);
    const uint16_t mask = s_deferredMask;
    const uint16_t values = s_deferredValues;
    s_deferredMask = 0;
    portEXIT_CRITICAL(&s_deferredMux);
    if (mask == 0) continue;
    if (!writeOutputs(mask, values, 50)) {
      // Keep the request so the LED catches up once the bus recovers.
      portENTER_CRITICAL(&s_deferredMux);
      const uint16_t newer = s_deferredMask;
      s_deferredValues = (values & mask & ~newer) | (s_deferredValues & newer);
      s_deferredMask |= mask;
      portEXIT_CRITICAL(&s_deferredMux);
      vTaskDelay(pdMS_TO_TICKS(250));
    }
    // Future encoder polling (integration plan, section 5) belongs here,
    // outside TFT drawing.
  }
}

} // namespace

bool begin() {
#ifdef TFT_LEGACY_WIRING
  Serial.println(F("MCP23017: not started (TFT legacy wiring uses GPIO32/33)"));
  return false;
#endif
  if (s_mutex == nullptr) s_mutex = xSemaphoreCreateMutex();
  if (s_mutex == nullptr) return false;

  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQ_HZ);
  Wire.setTimeOut(10);
  s_busUp = true;

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_olat = OLAT_INITIAL;
  s_ready = configureLocked() && verifyLocked();
  xSemaphoreGive(s_mutex);

  if (!s_ready) {
    s_errors++;
    Serial.println(F("MCP23017: no response at 0x20; keying router stays disabled"));
    return false;
  }
  xTaskCreatePinnedToCore(serviceTask, "McpIo", 2560, nullptr, 3, nullptr, 0);
  return true;
}

bool ready() { return s_ready; }

bool writeOutputs(uint16_t mask, uint16_t values, uint32_t timeoutMs) {
  mask &= OUTPUT_MASK;
  if (!s_ready || s_mutex == nullptr) return false;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) {
    s_errors++;
    return false;
  }
  const bool ok = applyLocked(static_cast<uint16_t>((s_olat & ~mask) | (values & mask)));
  xSemaphoreGive(s_mutex);
  return ok;
}

void setOutputDeferred(uint8_t pin, bool high) {
  const uint16_t b = pinBit(pin) & OUTPUT_MASK;
  portENTER_CRITICAL(&s_deferredMux);
  s_deferredMask |= b;
  if (high) {
    s_deferredValues |= b;
  } else {
    s_deferredValues &= static_cast<uint16_t>(~b);
  }
  portEXIT_CRITICAL(&s_deferredMux);
}

bool readInputs(uint16_t &levels, uint32_t timeoutMs) {
  if (!s_ready || s_mutex == nullptr) return false;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) {
    s_errors++;
    return false;
  }
  const bool ok = readPair(REG_GPIOA, levels);
  if (!ok) s_errors++;
  xSemaphoreGive(s_mutex);
  return ok;
}

bool busReady() { return s_busUp && s_mutex != nullptr; }

bool writeDeviceByte(uint8_t addr, uint8_t value, uint32_t timeoutMs) {
  if (!busReady()) return false;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return false;
  Wire.beginTransmission(addr);
  Wire.write(value);
  const bool ok = Wire.endTransmission() == 0;
  xSemaphoreGive(s_mutex);
  return ok;
}

bool readDeviceByte(uint8_t addr, uint8_t &value, uint32_t timeoutMs) {
  if (!busReady()) return false;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return false;
  const bool ok = Wire.requestFrom(addr, static_cast<uint8_t>(1)) == 1;
  if (ok) value = static_cast<uint8_t>(Wire.read());
  xSemaphoreGive(s_mutex);
  return ok;
}

uint32_t errorCount() { return s_errors; }

bool probe(uint8_t addr, uint32_t timeoutMs) {
  if (!busReady()) return false;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return false;
  Wire.beginTransmission(addr);
  const bool ack = Wire.endTransmission() == 0;
  xSemaphoreGive(s_mutex);
  return ack;
}

} // namespace McpIo
