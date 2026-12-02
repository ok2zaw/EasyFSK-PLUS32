#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// Front-panel rotary encoder on the MCP23017 (MCP_ENC_A/B/BTN, Pins.h),
// polled every 1 ms (docs/tft-integration-plan.md section 5) by a
// low-priority task on core 0 (EncoderDecoder does the decoding).
//
// Global action, always active:
//   - long press (1 s): toggle the TFT theme dark <-> light (config
//     "tftTheme", saved).
// Rotation steps and short clicks are counted for the coming TFT menu.
//
// Without the MCP (TFT legacy wiring, or the MCP did not answer) begin()
// returns false and nothing runs.
// ---------------------------------------------------------------------------

namespace Encoder {

bool begin();

// Steps (+/-) and clicks since the last call; for the menu.
int32_t takeSteps();
uint32_t takeClicks();

// Shared with the serial console and the web: flips config "tftTheme".
bool toggleTftTheme();

} // namespace Encoder
