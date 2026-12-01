#include "KeyRouter.h"
#include "McpIo.h"
#include "Pins.h"

#include <Arduino.h>

namespace KeyRouter {

namespace {

constexpr uint16_t SEL_BIT = static_cast<uint16_t>(1u << MCP_KEY_SEL);
constexpr uint16_t EN_BIT = static_cast<uint16_t>(1u << MCP_KEY_EN);

bool s_armed = false;

} // namespace

bool begin() {
  digitalWrite(KEY_DATA_PIN, LOW);
  s_armed = false;
  return McpIo::writeOutputs(SEL_BIT | EN_BIT, 0);
}

bool arm(Branch branch) {
  digitalWrite(KEY_DATA_PIN, LOW);
  s_armed = false;
  const uint16_t sel = (branch == Branch::Cw) ? SEL_BIT : 0;
  const bool ok = McpIo::writeOutputs(EN_BIT, 0) &&
                  McpIo::writeOutputs(SEL_BIT, sel) &&
                  McpIo::writeOutputs(EN_BIT, EN_BIT);
  if (!ok) {
    McpIo::writeOutputs(EN_BIT, 0);
    return false;
  }
  s_armed = true;
  return true;
}

bool disarm() {
  digitalWrite(KEY_DATA_PIN, LOW);
  s_armed = false;
  return McpIo::writeOutputs(EN_BIT, 0);
}

bool isArmed() { return s_armed; }

} // namespace KeyRouter
