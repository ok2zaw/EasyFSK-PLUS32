#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// Front-panel rotary encoder on the MCP23017 (MCP_ENC_A/B/BTN, Pins.h),
// polled every 1 ms (docs/tft-integration-plan.md section 5) by a
// low-priority task on core 0 (EncoderDecoder does the decoding).
//
// Actions by mode: see EncoderControl.h. CW speed and the PC level are
// live (saved 0.4 s after the knob rests); pitch and the RTTY menu items
// are previewed while turning and saved by one short press (10 s idle
// reverts them).
//
// Without the MCP (TFT legacy wiring, or the MCP did not answer) only the
// virtual knob works: inject() feeds the same events from the web UI
// (POST /api/encoder), so the menu can be used and tested remotely.
// ---------------------------------------------------------------------------

namespace Encoder {

// Returns true when the real knob (MCP23017) is available; the task (and
// the virtual knob) runs either way.
bool begin();

enum class Action : uint8_t { Left, Right, Click, LongPress, Hold };
// Virtual knob: queues one event as if it came from the encoder. False if
// the queue is full or the task is not running.
bool inject(Action action);

// Steps (+/-) and clicks since the last call; for the menu.
int32_t takeSteps();
uint32_t takeClicks();

// Totals since boot (real knob and virtual knob), for the hardware check.
struct Counters {
  int32_t steps = 0;
  uint32_t clicks = 0, longPresses = 0, holds = 0;
};
Counters counters();
bool hardwareKnob(); // MCP23017 present, the real knob is polled

// Shared with the serial console and the web: flips config "tftTheme".
bool toggleTftTheme();

} // namespace Encoder
