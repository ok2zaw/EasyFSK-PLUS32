#pragma once

#include <Arduino.h>

// ---------------------------------------------------------------------------
// Status display: ST7789 320x240 SPI TFT (firmware 0.2.x). Replaces the
// 16x2 I2C LCD of 0.1.x; the call interface is unchanged so TxManager and
// main.cpp keep their original call sites.
//
// Every function below only posts a small event to a fixed-size queue and
// returns immediately (never blocks, never touches SPI or I2C). A dedicated
// low-priority display task on core 0 resets the panel through the
// MCP23017, initializes it and does all drawing -- outside TxManager, the
// timer ISRs and the serial pollers (docs/tft-integration-plan.md,
// section 6). If the queue is full an event is dropped and counted; keying
// is never delayed by the display.
//
// The task also polls, on its own: the TxManager status (RX/TX/INHIBIT,
// pending buffer), the RX audio level/clipping from AdcMonitor and the
// Ethernet link/IP address.
//
// Screen (landscape 320x240):
//   header   callsign | TX source (FSK1/FSK2/RTS/WEB/CWK) | FSK polarity
//   badge    RX / TX / INHIBIT / KEY ERR, plus pending TX buffer
//   level    RX audio level bar with CLIP indicator
//   text     four lines of transmitted characters (liveLcdText)
//   footer   LAN state / IP address, firmware version
// The spectrum/waterfall from the TFT demo is not shown yet: it needs the
// real ADC FFT path (integration plan, step 6).
// ---------------------------------------------------------------------------

namespace StatusDisplay {

// Creates the event queue and the display task. Call after McpIo::begin()
// (the task pulses the TFT reset line on the MCP23017).
void begin();

// Boot splash (callsign, firmware version, PTT/PA timing), shown for about
// two seconds by the display task. Does not delay setup().
void showSplash(const char *callsign, const char *fwVersion, uint16_t pttLeadMs,
                 uint16_t pttTailMs);

// Status badge text: "RX" / "INHIBIT" / "KEY ERR" (from TxManager).
void showStatus(const char *status);

// Called when PTT asserts: header shows callsign, TX source label and FSK
// polarity; the badge switches to "TX".
void refreshLine1(const char *callsign, const char *sourceLabel, bool markHigh);

// Starts a new line in the TX text area (start and end of every TX), so
// earlier transmissions stay readable above it.
void resetTxLine();

// Appends one character that actually started transmitting. Printable
// ASCII only; CR/LF become a single space. Called from TxManager's task.
void appendTxChar(uint8_t asciiByte);

// Diagnostics: events dropped because the display queue was full.
uint32_t droppedEvents();

} // namespace StatusDisplay
