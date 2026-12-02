#include "HwCheck.h"

#include "AdcMonitor.h"
#include "ConfigStore.h"
#include "Encoder.h"
#include "KeyRouter.h"
#include "McpIo.h"
#include "PcAudio.h"
#include "Pins.h"
#include "StatusDisplay.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>

namespace HwCheck {

namespace {

const char *nameFor(uint8_t addr) {
  switch (addr) {
    case MCP23017_ADDR: return "MCP23017 (I/O expander)";
    case MCP4017_ADDR: return "MCP4017 (PC audio digipot)";
    default: return "unknown device";
  }
}

void handle(AsyncWebServerRequest *request) {
  JsonDocument doc;
  doc["ok"] = true;

  // I2C bus and devices.
  JsonObject i2c = doc["i2c"].to<JsonObject>();
  i2c["bus"] = McpIo::busReady();
#ifdef TFT_LEGACY_WIRING
  i2c["note"] = "TFT legacy wiring: GPIO32/33 drive the TFT, no I2C bus";
#endif
  JsonArray found = i2c["devices"].to<JsonArray>();
  if (McpIo::busReady()) {
    for (uint8_t addr = 0x08; addr <= 0x77; ++addr) {
      if (!McpIo::probe(addr, 5)) continue;
      JsonObject d = found.add<JsonObject>();
      char hex[6];
      snprintf(hex, sizeof(hex), "0x%02X", addr);
      d["addr"] = hex;
      d["name"] = nameFor(addr);
    }
  }
  i2c["errors"] = McpIo::errorCount();

  // MCP23017 and the encoder inputs.
  JsonObject mcp = doc["mcp23017"].to<JsonObject>();
  mcp["ready"] = McpIo::ready();
  uint16_t levels = 0;
  if (McpIo::ready() && McpIo::readInputs(levels, 20)) {
    char hex[8];
    snprintf(hex, sizeof(hex), "0x%04X", levels);
    mcp["gpio"] = hex;
    JsonObject enc = mcp["encoder"].to<JsonObject>();
    enc["a"] = (levels >> MCP_ENC_A) & 1;
    enc["b"] = (levels >> MCP_ENC_B) & 1;
    enc["buttonPressed"] = ((levels >> MCP_ENC_BTN) & 1) == 0; // active LOW
  }

  JsonObject knob = doc["encoder"].to<JsonObject>();
  knob["hardware"] = Encoder::hardwareKnob();
  const Encoder::Counters c = Encoder::counters();
  knob["steps"] = c.steps;
  knob["clicks"] = c.clicks;
  knob["longPresses"] = c.longPresses;
  knob["holds"] = c.holds;

  // MCP4017: state, wanted and actual wiper.
  JsonObject pc = doc["mcp4017"].to<JsonObject>();
  pc["state"] = PcAudio::stateName();
  const uint8_t pct = ConfigStore::get().pcAudioPct;
  pc["levelPct"] = pct;
  pc["wiperWanted"] = PcAudio::wiperFor(pct);
  uint8_t wiper;
  if (PcAudio::readWiper(wiper)) pc["wiperRead"] = wiper;

  doc["keyRouterArmed"] = KeyRouter::isArmed();

  JsonObject tft = doc["tft"].to<JsonObject>();
  tft["spiHz"] = TFT_SPI_HZ;
  tft["fps"] = StatusDisplay::framesPerSecondX10() / 10.0f;
  tft["droppedEvents"] = StatusDisplay::droppedEvents();

  const AdcMonitor::Snapshot adc = AdcMonitor::getSnapshotPeek();
  JsonObject a = doc["adc"].to<JsonObject>();
  a["running"] = adc.valid;
  a["levelPct"] = adc.levelPct;
  a["clipEvents"] = adc.clipEvents;

  String body;
  serializeJson(doc, body);
  request->send(200, "application/json", body);
}

} // namespace

void registerRoutes(AsyncWebServer &server) { server.on("/api/hwcheck", HTTP_GET, handle); }

} // namespace HwCheck
