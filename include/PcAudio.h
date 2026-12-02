#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// Audio level from the TRX to the PC sound card: MCP4017 digital rheostat
// (I2C 0x2F, 128 steps) in the OZ3 branch of the RX audio front end
// (docs/RX_audio_frontend_OZ.docx). The ADC (GPIO34) gain is a manual trim
// and is not touched here.
//
// The MCP4017 is volatile (mid-scale after power-up), so the stored level
// (config "pcAudioPct", 0-100 %) is written at start and on every change,
// verified by reading the wiper back. A small task follows the config; a
// missing chip is retried every 5 s and reported, never fatal.
// ---------------------------------------------------------------------------

namespace PcAudio {

enum class State : uint8_t { Off, Missing, Ok };

// Starts the follower task; does nothing without the I2C bus (TFT legacy
// wiring). Call after McpIo::begin() and ConfigStore::begin().
void begin();

State state();
const char *stateName(); // "off" | "missing" | "ok"

// Reads the wiper back from the chip (hardware check); false if absent.
bool readWiper(uint8_t &wiper);

// Percentage -> wiper position, with PC_AUDIO_WIPER_INVERT (Pins.h).
uint8_t wiperFor(uint8_t pct);

} // namespace PcAudio
