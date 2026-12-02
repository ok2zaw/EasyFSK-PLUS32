#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// MCP23017 I2C GPIO expander -- the single owner of the I2C bus and of every
// MCP register access (docs/tft-integration-plan.md, section 6 "McpIo").
//
// Pin numbers are MCP_* bit indexes from Pins.h (0-7 = GPA, 8-15 = GPB).
//
// Two kinds of output write:
//   - writeOutputs(): synchronous and verified (OLAT/IODIR read back). Used
//     for safety-relevant lines -- KEY_SEL/KEY_EN routing and TFT reset.
//     Returns false on any bus error, mutex timeout or read-back mismatch.
//   - setOutputDeferred(): only records the wanted level. A low-priority
//     service task applies accumulated changes every few milliseconds.
//     Intended for indicator LEDs, so TxManager never waits on I2C for them.
//
// Keying data never goes over I2C: individual FSK bits and CW elements stay
// on KEY_DATA_PIN, driven directly by the timer ISRs.
// ---------------------------------------------------------------------------

namespace McpIo {

// Starts I2C, presets output latches (KEY_EN=0, KEY_SEL=0, TFT_RST=1, LEDs
// off) BEFORE switching pins to outputs, then starts the service task.
// Returns false if the MCP did not acknowledge; ready() stays false and all
// later writes fail, which keeps the router disabled (fail-safe).
bool begin();
bool ready();

// Verified write of the bits selected by `mask` to `values`.
bool writeOutputs(uint16_t mask, uint16_t values, uint32_t timeoutMs = 20);

// Deferred (coalesced) single-pin write, applied by the service task.
void setOutputDeferred(uint8_t pin, bool high);

// Reads GPIOA/GPIOB input levels. Returns false on bus error/timeout.
bool readInputs(uint16_t &levels, uint32_t timeoutMs = 20);

// Other single-byte I2C devices on the same bus (MCP4017 digipot), under
// the same bus lock. Work whenever the bus was started, even if the
// MCP23017 itself did not answer. False on NACK, timeout or no bus.
bool busReady();
bool writeDeviceByte(uint8_t addr, uint8_t value, uint32_t timeoutMs = 20);
bool readDeviceByte(uint8_t addr, uint8_t &value, uint32_t timeoutMs = 20);

// Diagnostics.
uint32_t errorCount();
// True if a device acknowledges at `addr` (address-only write), under the
// bus lock. For the hardware check page; false without a bus.
bool probe(uint8_t addr, uint32_t timeoutMs = 20);

} // namespace McpIo
