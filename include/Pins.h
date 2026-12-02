#pragma once

// ---------------------------------------------------------------------------
// GPIO mapping for EasyFSK-PLUS32 on the Impero32 board (ESP32-WROOM-32U).
//
// Firmware 0.2.x: TFT/MCP23017/shared-key hardware from
// docs/tft-integration-plan.md (agreed 2026-11-30). The 16x2 I2C LCD and the
// nine-LED bargraph are gone; an ST7789 SPI TFT replaces them. The encoder,
// TFT reset, RX LED, encoder-select LEDs and the FSK/CW routing controls
// live on an MCP23017. FSK and CW share one keying GPIO (KEY_DATA_PIN) that
// an external 74HC238-style router splits into separate FSK and CW drivers.
//
// J1 budget: TFT 3 + I2C 2 + UARTs 4 + PTT 2 + KEY_DATA 1 + audio/INHIBIT/
// RTS 3 = all 15 signal GPIOs. Do NOT reassign these without re-checking the
// strapping notes below and in the integration plan.
// ---------------------------------------------------------------------------

// --- EasyFSK signal pins (J1 connector) -------------------------------------

// Main relay PTT output. Safety-critical: must default LOW at boot.
// J1/8 OUT3. No strapping role; external pull-down.
#define PTT_PIN 16

// PA/amplifier-stage PTT output. Safety-critical: must default LOW at boot.
// J1/12 MOSI. No strapping role; external pull-down.
#define PTT_PA_PIN 13

// Shared FSK/CW keying data (KEY_DATA), J1/7 OUT2. Exactly one generator
// owns it at a time: FskTimer during an RTTY session, CwTimer during a
// Winkey session, TxManager otherwise (held LOW). The external router
// forwards it to the FSK or CW driver according to MCP KEY_SEL, and only
// while MCP KEY_EN=1. GPIO5 is an SDIO-timing strap only; its internal
// pull-up level is harmless because KEY_EN has an external pull-down.
#define KEY_DATA_PIN 5

// Hardware inhibit input, active LOW (idle/not-inhibited = HIGH).
// J1/16 ADC2. Input-only, NO internal pull: external pull-up is mandatory.
// Firmware must use plain INPUT here, not INPUT_PULLUP -- see TxManager.cpp.
#define CPU_INH_PIN 35

// External hardware PTT-request input (RTS-style), active LOW, external
// pull-up expected (input-only pin, no internal pull available).
// J1/18 ADC4_PTT.
#define PTT_USB_RTS_PIN 39

// RX audio input for the continuous ADC monitor, level meter, and planned
// RTTY/FFT processing. ADC1 channel 6; input-only. J1/15 ADC1.
#define RX_AUDIO_ADC_PIN 34

// --- UART2 ------------------------------------------------------------------
//
// A second hardware UART, mode-switched between a second FSK/RTTY control
// input ("FSK2", 9600/8-N-1) and Winkey CW-keyer emulation (1200/8-N-2) --
// see WinkeyEmulator.h. UART1 (GPIO1/GPIO3, plain `Serial`) is unchanged.
#define UART2_TX_PIN 15 // J1/14 CS (TFT reset moved to the MCP23017)
#define UART2_RX_PIN 36 // J1/17 GPIO36_ADC3, input-only

// --- ST7789 TFT on a dedicated, write-only SPI bus --------------------------
//
// TFT CS is tied to GND (removable jumper) and MISO/SDO is not connected,
// so the firmware cannot detect the panel. Reset is MCP GPA7 (MCP_TFT_RST).
//
// GPIO12 is the MTDI flash-voltage strap and MUST be LOW at reset for 3.3V
// flash: a 10k pull-down is required and the TFT module's DIN must not pull
// it HIGH. GPIO2 must allow LOW for the UART bootloader (10k pull-down if
// programming fails with the TFT connected). The J1 MISO/MOSI labels do not
// describe the function used here.
#define TFT_SCK_PIN 14  // J1/13 CLK
#define TFT_MOSI_PIN 12 // J1/11 MISO (used as TFT DIN)
#define TFT_DC_PIN 2    // J1/6 OUT1
#define TFT_CS_PIN -1   // tied to GND
#define TFT_PANEL_WIDTH 240  // panel native size in rotation 0
#define TFT_PANEL_HEIGHT 320
#define TFT_ROTATION 1       // landscape, 320x240
#ifndef TFT_SPI_HZ               // override with -D TFT_SPI_HZ=... for tests
#define TFT_SPI_HZ 20000000  // user-verified 20 MHz (9.5 fps) on the demo wiring 2026-12-02; mode 3, inversion off
#endif
#define TFT_INVERT false

#ifdef TFT_LEGACY_WIRING
// Bench-only build (env:impero32_tft_legacy): the standalone demo wiring
// from docs/tft-test.md, DIN 32 / D/C 33 / RES 15. These GPIOs are I2C and
// UART2 TX in the target design, so this build starts neither the MCP23017
// nor UART2; TX is refused (KEY ERR) because the key router is absent.
#undef TFT_MOSI_PIN
#undef TFT_DC_PIN
#define TFT_MOSI_PIN 32
#define TFT_DC_PIN 33
#define TFT_RST_GPIO 15 // direct GPIO reset instead of MCP GPA7
#endif

// --- I2C bus: MCP23017 (and future digipots) --------------------------------
//
// Off the ESP32's usual default I2C pins because GPIO21/22 are used by the
// Ethernet RMII interface. 3.3V pull-ups only (remove any 5V LCD pull-ups).
#define I2C_SDA_PIN 32 // J1/9 SDA
#define I2C_SCL_PIN 33 // J1/10 SCL
#define I2C_FREQ_HZ 400000
#define MCP23017_ADDR 0x20 // A0/A1/A2 = GND
// MCP4017 digital rheostat (7-bit, fixed address 0x2F): audio level from
// the TRX to the PC sound card (OZ3 branch). Set PC_AUDIO_WIPER_INVERT to
// 1 if a higher wiper value lowers the level in the final circuit.
#define MCP4017_ADDR 0x2F
#define PC_AUDIO_WIPER_INVERT 0

// MCP23017 bit numbers: 0-7 = GPA0-GPA7, 8-15 = GPB0-GPB7.
#define MCP_ENC_A 0       // input, encoder A (encoder firmware not implemented)
#define MCP_ENC_B 1       // input, encoder B
#define MCP_ENC_BTN 2     // input, encoder push button, active LOW
#define MCP_LED_RX 3      // output, RX indicator, HIGH = lit while receiving
#define MCP_LED_SEL_RX 4  // output, encoder target: RX level
#define MCP_LED_SEL_TX 5  // output, encoder target: TX level
#define MCP_LED_SEL_CW 6  // output, encoder target: CW speed
#define MCP_TFT_RST 7     // output, TFT reset, active LOW, external 10k pull-up
#define MCP_KEY_SEL 8     // GPB0 output, 0 = FSK branch, 1 = CW branch, 10k pull-down
#define MCP_KEY_EN 9      // GPB1 output, 0 = both branches LOW, 10k pull-down

// --- Ethernet (onboard LAN8720A, RMII) --------------------------------------
//
// These are fixed by the ESP32's RMII MAC and are NOT reassignable -- listed
// here only for reference/completeness, ETH.begin() doesn't take them as
// arguments on this core.
//   TXD0=GPIO19  TXEN=GPIO21  TXD1=GPIO22
//   RXD0=GPIO25  RXD1=GPIO26  CRS_DV=GPIO27
//   MDC=GPIO23   MDIO=GPIO18

// GPIO17 gates the external 50MHz oscillator's output-enable pin on this
// board. Must be driven HIGH *before* calling ETH.begin() -- do NOT pass it
// as ETH.begin()'s own `power` pin argument, that causes reset conflicts on
// Impero32 specifically (confirmed by the board's own bring-up example).
#define ETH_OSC_EN_PIN 17

// NOTE: the rest of the Ethernet PHY configuration (PHY type/address, MDC/
// MDIO pins, clock mode) is NOT defined here as plain macros, even though
// conceptually it belongs in this file. arduino-esp32's <ETH.h> reads
// ETH_PHY_TYPE/ETH_PHY_ADDR/ETH_PHY_MDC/ETH_PHY_MDIO/ETH_PHY_POWER/
// ETH_CLK_MODE as preprocessor macros that must already be defined (with
// their *enum* values, e.g. ETH_PHY_LAN8720/ETH_CLOCK_GPIO0_IN, which only
// exist once <ETH.h>'s own headers are visible) at the point <ETH.h> is
// first included in a translation unit -- so they have to live directly in
// main.cpp, immediately before its `#include <ETH.h>`, not in a header
// that might be included in a different order elsewhere. See main.cpp for
// the actual values (PHY address 1, MDC=GPIO23, MDIO=GPIO18,
// ETH_CLOCK_GPIO0_IN) -- they match this board's wiring exactly, this
// comment just explains why they aren't here too.
