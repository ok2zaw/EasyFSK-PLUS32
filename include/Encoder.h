#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// Front-panel rotary encoder on the MCP23017 (MCP_ENC_A/B/BTN, Pins.h),
// polled every 1 ms (docs/tft-integration-plan.md section 5) by a
// low-priority task on core 0 (EncoderDecoder does the decoding).
//
// Actions by mode (EncoderControl.h): in CW the knob sets the CW speed, a
// short press switches it to the CW pitch; in every mode holding 3 s
// switches it to the PC audio level (MCP4017) and releasing after 1-3 s
// toggles the TFT theme. Changes show on the TFT at once and are saved
// to the config 0.4 s after the knob rests.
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
