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
// Screen (landscape 320x240), design of the standalone TFT demo:
//   header    "EasyFSK PLUS", RTTY|CW / RX|TX, status badge RX/TX/INHIBIT/KEY ERR
//   row 2     Mark/Space tones (RTTY) or CW pitch, speed by mode (baud and
//             shift, or TX WPM plus the decoded RX WPM), RX input level bar
//             (red while clipping)
//   row 3     RX: tuning error (TUNE +/-Hz, from the FFT mark/space or CW
//             pitch peak while the decoder squelch is open); TX: source, polarity, pending
//             buffer; IP address or NO AUDIO on the right
//   spectrum  real 1024-point FFT of the GPIO34 RX audio (10 kHz, 9.77 Hz
//             bins) with tuning guides; the scene follows rxMonitorMode
//   waterfall 60 rows with dashed tuning guides
//   text      TX characters while transmitting (+5 s), else RTTY or CW
//             text decoded by RxDecoder (SIG = squelch open)
// ---------------------------------------------------------------------------

namespace StatusDisplay {

// Resets and initializes the panel synchronously (about 1 s, same sequence
// as the standalone demo), then creates the event queue and the display
// task. Call after McpIo::begin() (TFT reset is on the MCP23017).
void begin();

// Boot splash (callsign, firmware version, PTT/PA timing), shown for about
// two seconds by the display task. Does not delay setup().
void showSplash(const char *callsign, const char *fwVersion, uint16_t pttLeadMs,
                 uint16_t pttTailMs);

// Status badge text: "RX" / "INHIBIT" / "KEY ERR" (from TxManager).
void showStatus(const char *status);

// Encoder feedback (Encoder.cpp): which value the knob adjusts (0 = none,
// 1 = CW speed, 2 = CW pitch, 3 = PC audio level, 4..7 = editing RTTY
// MARK / SHIFT / BAUD / REV, 8 = RTTY menu list), the live CW values and a
// short label (max 15 chars, right of row 44): "> SHIFT 170" in the list,
// "MARK 2135 Hz*" while editing (* = not saved yet).
void showEncoder(uint8_t target, uint8_t speedWpm, uint16_t pitchHz, const char *label,
                 bool changed);

// Called when PTT asserts: header shows the TX source label and FSK
// polarity; the badge switches to "TX".
void refreshLine1(const char *callsign, const char *sourceLabel, bool markHigh);

// Starts a new line in the TX text area (start and end of every TX), so
// earlier transmissions stay readable above it.
void resetTxLine();

// Appends one character that actually started transmitting. Printable
// ASCII only; CR/LF become a single space. Called from TxManager's task.
void appendTxChar(uint8_t asciiByte);

// Appends one decoded RX character (RxDecoder task). Same filtering.
void appendRxChar(uint8_t asciiByte);

// Diagnostics: events dropped because the display queue was full.
uint32_t droppedEvents();
// Spectrum+waterfall frames drawn per second (x10), averaged over ~5 s.
uint16_t framesPerSecondX10();

// Signal offset from the configured tones (RTTY: mark/space, CW: pitch),
// measured on the TFT's FFT while the decoder squelch is open; false when
// there is no valid measurement. Used by the decoder's AFC.
bool tuningOffset(float &hz);

} // namespace StatusDisplay
