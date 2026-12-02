#pragma once

class AsyncWebServer;

// GET /api/hwcheck: one-shot hardware report for bring-up (I2C scan,
// MCP23017 inputs incl. raw encoder A/B/button, encoder counters, MCP4017
// wanted vs read-back wiper, key router, TFT, ADC). Read-only; the I2C scan
// takes the bus lock briefly per address.
namespace HwCheck {

void registerRoutes(AsyncWebServer &server);

} // namespace HwCheck
