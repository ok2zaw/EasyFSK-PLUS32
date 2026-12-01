#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// Shared FSK/CW keying router (docs/tft-integration-plan.md, section 4).
//
// KEY_DATA_PIN (GPIO5) carries the keying data of whichever generator owns
// the current transmission. MCP KEY_SEL picks the external branch (0 = FSK,
// 1 = CW) and MCP KEY_EN enables it; with KEY_EN = 0 both branch outputs
// are LOW whatever KEY_DATA does.
//
// KEY_SEL follows the actual source of each TX session, chosen by TxManager
// -- never the UART2 configuration alone (UART1 can send FSK while UART2 is
// in Winkey mode). Only TxManager's task calls arm()/disarm(); I2C is used
// once per session change, never per bit or element.
// ---------------------------------------------------------------------------

namespace KeyRouter {

enum class Branch : uint8_t { Fsk = 0, Cw = 1 };

// Disables the router (KEY_EN = 0, KEY_SEL = FSK). Call after McpIo::begin().
bool begin();

// Branch-change sequence. Precondition: both generators are stopped.
//   KEY_DATA LOW (direct GPIO) -> KEY_EN = 0 (verified) -> KEY_SEL (verified)
//   -> KEY_EN = 1 (verified).
// The caller then sets the generator's initial level and starts the usual
// PTT/PA sequence. On any failure the router is left disabled (best effort)
// and false is returned: the caller must refuse to start the session.
bool arm(Branch branch);

// KEY_DATA LOW immediately (no I2C wait), then KEY_EN = 0 over I2C.
// Returns the I2C result; KEY_DATA is LOW either way.
bool disarm();

bool isArmed();

} // namespace KeyRouter
