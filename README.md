# EasyFSK-PLUS32

An ESP32 port of [EasyFSK-PLUS](https://github.com/ok2zaw/EasyFSK-PLUS) — an
RTTY/FSK keyer with PTT/PA relay sequencing, a status TFT, and USB-serial
control from N1MM+ and similar logging/contest software.

This is a **separate, standalone firmware**, not a fork or branch of the
original AVR/Nano project, which remains unchanged. It targets the
**Impero32** board (ESP32-WROOM-32U with an onboard LAN8720A Ethernet PHY)
and keeps the original's careful FSK/PTT bit-timing discipline while adding
wired LAN connectivity: a web UI for configuration, live monitoring, and
manual transmit.

## Status

Early first pass at the full architecture — build-verified and covered by
127 host-side tests for Baudot, Morse, TX sequencing, serial control,
configuration, the web UI, and the Winkey parser, but not yet tested on real
hardware. Every module is a direct, deliberate port of the
corresponding AVR logic (see comments throughout the source referencing
`TinyFSK_ZAW_01.cpp`), restructured only where the ESP32 architecture
required it (see "What's different from the AVR original" below).

See [`docs/design-decisions.md`](docs/design-decisions.md) for the full,
running design log — including several **planned features not yet
implemented in this code** (RTTY tuning indicator + spectrum waterfall,
signal-quality meter, RX/TX audio level digipot trim via the rotary
encoder, and an RTTY receive decoder).

**Firmware 0.2.0-dev** implements the hardware of the
[TFT/MCP/shared-key integration plan](docs/tft-integration-plan.md): the
16x2 I2C LCD is replaced by an ST7789 320x240 SPI TFT, the RX LED and TFT
reset move to an MCP23017, and FSK/CW share GPIO5 (`KEY_DATA`) through an
external router controlled by MCP `KEY_SEL`/`KEY_EN`. It is **not yet
bench-verified** on the new wiring; the TFT screen was verified on the
demo wiring (`pio run -e impero32_tft_legacy`, no MCP/UART2). The TFT uses
the demo's design ("EasyFSK PLUS"): real RX-audio spectrum and waterfall
(GPIO34, 1024-point FFT at 10 kHz) with tuning guides, status, TX source,
input level, speed by mode and TX text. RX text awaits a decoder. Encoder
handling is not implemented. 0.1.x (LCD, separate CW output on GPIO12) is the `main` branch.

## Hardware

- Board: Impero32 (ESP32-WROOM-32U, no PSRAM, onboard LAN8720A RMII PHY).
  4MB flash is sufficient (see `partitions.csv`); 16MB-revision boards work
  unmodified.
- An external, opto-isolated USB-serial adapter is recommended for the
  N1MM/logger link, wired to the same UART0 pins the board's J1 header
  exposes (not the board's own onboard USB port).

### GPIO mapping

| Signal | GPIO | Notes |
|---|---|---|
| `KEY_DATA_PIN` | 5 | Shared FSK/CW keying data; the external router sends it to the FSK or CW driver |
| `PTT_PIN` | 16 | Main relay PTT, safety-critical, defaults LOW |
| `PTT_PA_PIN` | 13 | PA/amp-stage PTT, safety-critical, defaults LOW |
| `CPU_INH_PIN` | 35 | Hardware inhibit input (active LOW, **mandatory external pull-up**) |
| `PTT_USB_RTS_PIN` | 39 | External hardware PTT-request input (active LOW, **mandatory external pull-up**) |
| `RX_AUDIO_ADC_PIN` | 34 | RX audio level monitor (ADC1, DMA 20 kHz) |
| UART2 TX / RX | 15 / 36 | FSK2 at 9600/8-N-1 or Winkey CW at 1200/8-N-2; RX is input-only |
| TFT SCK / DIN / D/C | 14 / 12 / 2 | ST7789, write-only SPI at 20 MHz mode 3 (verified on the demo wiring; drop `TFT_SPI_HZ` if the final wiring shows errors); TFT CS to GND, reset on MCP GPA7. **GPIO12 needs a 10k pull-down** (flash-voltage strap) |
| I2C SDA / SCL (MCP23017 @ 0x20) | 32 / 33 | 400 kHz, 3.3V pull-ups; moved off the ESP32 defaults — those pins are used by Ethernet |
| Ethernet | 19/21/22/25/26/27 (RMII data), 23/18 (MDC/MDIO), 17 (oscillator enable), 0 (REFCLK in) | Fixed by the ESP32 EMAC; PHY address is **1**, not the arduino-esp32 default of 0 |

MCP23017: GPA0/1/2 encoder A/B/button (inputs, not used by firmware yet),
GPA3 RX LED, GPA4-6 encoder-target LEDs, GPA7 TFT reset, GPB0 `KEY_SEL`
(0=FSK, 1=CW), GPB1 `KEY_EN` (0=both branches LOW). `KEY_SEL`, `KEY_EN` and
TFT reset need external resistors (pull-down, pull-down, pull-up) because
the MCP starts with all pins as inputs.

See `include/Pins.h` and the integration plan for the full rationale.
GPIO12 is the ESP32 flash-voltage strap; HIGH at reset can select 1.8V
flash supply and prevent boot with 3.3V flash, so the TFT module must not
pull its DIN input HIGH. GPIO2 must allow LOW for the UART bootloader.

### Boot and input safety

`PTT_PIN`, `PTT_PA_PIN`, and `KEY_DATA_PIN` are driven LOW as the first
operation in `setup()`, before Serial, LittleFS, I2C, the TFT, Ethernet, or
timers are initialized. Then the MCP23017 is configured with `KEY_EN=0`,
and only after that is the TFT reset and initialized.
Firmware cannot control the earlier ESP32 ROM bootloader window, so the relay
driver hardware should also provide external pull-downs on both PTT outputs.
The `KEY_EN` pull-down keeps both keying branches LOW until firmware takes
control.

Each TX session arms the router for its actual source (FSK for UART1,
UART2 FSK2 and web; CW for Winkey): `KEY_DATA` LOW, `KEY_EN=0`, `KEY_SEL`,
`KEY_EN=1`, each MCP write verified by read-back. After the PA tail the
router is disabled again. If the MCP does not answer, the session is
refused and the TFT shows `KEY ERR`. Inhibit drops PTT, PA and `KEY_DATA`
directly, before `KEY_EN` is cleared over I2C. RTS-only PTT never enables a
branch.

GPIO35 (`CPU_INH_PIN`) and GPIO39 (`PTT_USB_RTS_PIN`) have no internal pull
resistors. Both active-LOW inputs therefore require external pull-ups; do not
operate the board with either input floating. Asserting inhibit cancels the
active transmission and all queued TX commands before forcing both PTT outputs
LOW.

## Building

Requires [PlatformIO](https://platformio.org/). Easiest path: open this
folder in **Visual Studio Code** with the **PlatformIO IDE** extension
installed (`.vscode/extensions.json` prompts VS Code to recommend it on
first open) — it will offer to install the extension, then download the
`espressif32` platform and all `lib_deps` automatically on first build.

From the PlatformIO sidebar (or the CLI, from the project root):

```sh
pio run                       # build firmware
pio run --target upload       # flash firmware
pio run --target uploadfs     # build + flash the web UI (data/) to LittleFS
pio test -e native -e native_winkey -e native_config -e native_config_store -e native_serial_control -e native_web_interface
```

Flash both the firmware and the filesystem image — the web UI lives in
`data/index.html` and is served from LittleFS, not compiled into the
firmware image.

After the first USB flash, updates also work over the network (web UI,
**Backup / Update** tab, or the CLI):

```sh
curl -F "file=@.pio/build/impero32/firmware.bin" http://<device-ip>/api/update/firmware
curl -F "file=@data/index.html" http://<device-ip>/api/update/web
```

The firmware goes to the spare OTA slot (`partitions.csv`, app0/app1) and
the device switches to it only after the whole image verified, then
restarts (about 10 s in total). A web-file upload replaces only that file,
so `/config.json` is kept; `uploadfs` rewrites the whole LittleFS partition
and resets the configuration to defaults. Both are refused while
transmitting. `/api/system` reports the running slot (`appSlot`).

The build environment is pinned in `platformio.ini`: PlatformIO Espressif32
7.1.3 with Arduino-ESP32 2.0.17 and exact library versions. The 0.2.0-dev
build uses 1,174,265 bytes of its 1,966,080-byte application slot (59.7%). Hardware testing is still required.

Standalone ST7789 TFT wiring, synthetic FFT spectrum/waterfall demo,
dark/light themes, RX/TX text line and serial commands:
[`docs/tft-test.md`](docs/tft-test.md) (`pio run -e impero32_tft_test`).
This uses the earlier temporary wiring (MOSI 32, D/C 33, RST 15), not the
0.2.x target pins.

## Configuration

All settings (callsign, baud rate, FSK polarity, PTT/PA lead-tail timing,
network) are stored as JSON at `/config.json` on LittleFS, editable via:

- The web UI's **Configuration** tab (`http://<device-ip>/`), or
- The serial `~` configuration menu, same command letters as the AVR
  original (`0`/`1` polarity, `4`/`5`/`7` baud, `L`/`T`/`l`/`t` PTT/PA
  lead/tail, `C` callsign, `D`/`d` live TX text on the TFT, `?` show current config).

Configuration saves are transactional: firmware writes and verifies
`/config.tmp` before atomically replacing `/config.json`. A short write or
rename failure therefore leaves both the running configuration and the last
valid persisted configuration unchanged.

Radio timing, polarity, UART2 mode, and CW speed changes are applied live while
idle. Network hostname/DHCP/static-address changes are persisted immediately
but take effect after the next restart or power cycle.

The TFT colour theme (`tftTheme`: `dark` or `light`) is applied at once
from the **TFT** button in the web header or the Configuration tab.

Front-panel encoder (MCP23017), by the running RX mode:

| | CW | RTTY / FSK |
|---|---|---|
| rotate | CW speed, live | in the menu: select an item, or change the item being edited |
| short press | edit PITCH (10 Hz steps); next short press **confirms and saves** | open the menu → select MARK / SHIFT / BAUD / REV / EXIT → press to edit → turn → press **confirms and saves**, back to the list; EXIT closes |
| release after 1–3 s | while editing: set the default (700 Hz), confirm with a press; otherwise TFT theme | while editing: set the default (2125 Hz / 170 Hz / 45.45 / REV off), confirm with a press; otherwise TFT theme |
| hold 3 s | audio level to the PC, live (2 % steps); 1–3 s press = 50 %; short press or 10 s idle returns | same |

The RTTY menu also has **AFC** (after REV): the decoder follows a slightly
mistuned or drifting signal (up to half the shift; ±100 Hz in CW, where it
is switched from the web). Receive only — the saved Mark/Space and the TX
tones do not move; the TFT tuning row then shows `AFC +nn Hz`.

While editing, the change is applied at once (decoder, TFT, TX tones) but
not saved; `*` on the TFT marks an unsaved value. 10 s without touching the
knob reverts it and closes the menu. CW speed and the PC level are live and
saved 0.4 s after the knob rests.

For hardware bring-up, the Status tab's **Hardware check** (`GET
/api/hwcheck`) scans I²C, shows the raw encoder A/B/button levels and
counters, the MCP4017 wanted vs read-back wiper, the key router, TFT frame
rate and ADC state.

Without the hardware knob (or remotely) the web **Status** tab has a
virtual knob with the same actions (`POST /api/encoder`, `{"action":
"left" | "right" | "click" | "long" | "hold"}`).

The edited item is highlighted on the TFT and its value shown on the right
of the tuning row (e.g. `MARK 2125 Hz`). Mark/Space are also the TCI AFSK
TX tones.
Changes show on the TFT at once and are saved 0.4 s after the knob rests.

Audio levels: the level **from the TRX to the PC sound card** is set by an
MCP4017 digipot (I²C 0x2F, config `pcAudioPct`, 0–100 %, also a slider on
the web Status tab; restored at every start because the chip is volatile).
The level **into the ESP ADC (GPIO34)** is a manual trim on the board:
keep the TFT `IN` bar / web ADC meter below 70 % on signals, never in the
red (90 % or clipping); no-signal noise around 5 %.

The web UI also has a **Backup / Update** tab to download/upload
`config.json` directly.

## Web UI

Served over the wired LAN, no authentication (trusted-network assumption —
see the design doc if this needs revisiting for your setup):

- **Status** — live state (RX/TX/INHIBIT), PTT source, live transmitted
  text, and basic system info, pushed over a WebSocket.
- **Configuration** — all settings above, with inline hint text.
- **Send** — type text and Send / End / Abort, same semantics as the
  serial `[`/`]`/`\` commands. If idle, Send behaves like a self-contained
  `[text]`; if already transmitting, the text is appended to the buffer.
- **Backup / Update** — `config.json` download/upload, firmware update
  (OTA) and web-file update.

## UART2: FSK2 or Winkey CW

UART2 (GPIO15 TX / GPIO36 RX) has two modes, selected by the `uart2Mode`
setting:

- **`fsk2`** — a second RTTY control input at 9600/8-N-1, with the same
  `[` / `]` / `\` convention as the main serial link.
- **`cw`** — K1EL **WinKey** host-protocol emulation at 1200/8-N-2. Logging
  software configured for a WinKeyer keys CW on `KEY_DATA` (GPIO5,
  HIGH=key down) routed to the CW branch, with the same PTT/PA lead-tail
  sequencing as RTTY. RTTY uses the same GPIO routed to the FSK branch.

The emulator identifies itself as a **WK2 (revision 23)**. It supports:

- Text buffering (128 bytes) with backspace, clear buffer, and prosign merging.
- Speed, weighting, Farnsworth, key compensation, first-element extension, and
  PTT lead/tail — set either individually or all at once via Load Defaults.
- Buffered commands: PTT on/off, timed key-down, wait, NOP, and buffered speed
  change/cancel. Cancel restores the speed in force before the change.
- Key Immediate (tune carrier).
- Status reporting: BUSY and XOFF bits, sent both on request and unsolicited
  whenever the status changes while the host port is open.

Clear Buffer also stops the character currently being keyed, so a logger's
Esc key stops TX immediately.

Commands with no hardware equivalent on this board are accepted with the
correct parameter byte count, so the host's command stream stays in sync, but
are otherwise ignored: sidetone, speed pot, paddle, HSCW, dit/dah ratio, pin
config, buffer-pointer editing, and standalone messages. Get Values and Dump
EEPROM return zero-filled replies of the correct length. WK3-only admin
commands are tolerated the same way, but 9600-baud Winkey mode and serial echo
of sent characters are not implemented. None of this has yet been tested
against real logging software.

## What's different from the AVR original

The FSK/PTT timing *behavior* is preserved (same Baudot engine, same
PTT/PA lead-tail sequencing, same shift-state/USOS handling), but the
**architecture** changed where the ESP32 platform required or allowed an
improvement:

- **The keying pin is toggled directly from a hardware timer ISR**, not from
  `loop()`/task context — removes any dependency on scheduling latency,
  which matters once LAN/web traffic is competing for CPU. The ISR plays
  back Baudot symbols that a separate task (`TxManager`) computes and
  queues about one character-period ahead of time — at RTTY speeds
  (93–154ms/char) that's enormous slack. The TFT is drawn by its own
  low-priority task on the other core from an event queue, so live TX
  text costs the keying path only a non-blocking queue write.
- **PTT/PA lead-tail sequencing is a non-blocking state machine**
  (checked every ~2ms via `millis()`), not blocking `delay()`. This is a
  deliberate improvement: the AVR original ignores abort/end commands
  while a lead delay is in progress; this version keeps servicing them
  throughout, so an abort takes effect immediately even mid-lead-delay.
- **Config storage is LittleFS + JSON** (`/config.json`), not raw EEPROM
  byte addressing — this is also what the web UI's config and
  backup/restore endpoints read and write directly.
- **A `TxManager` task arbitrates all TX sources** (serial, UART2 in
  FSK2 or Winkey CW mode, the hardware RTS-style input, and the web Send
  button) through one command queue, allowing only one transmission at a
  time — the AVR original only ever had one (serial), so this
  concurrency didn't exist there.
- **Overlapping requests are sequenced, not dropped.** A new `[text]`
  that arrives while the previous transmission is still in its PTT/PA
  tail, or while a CW session is on air, starts as the next transmission
  once the current one has ended. CW text arriving during its own PTT
  tail continues keying without dropping PTT.
- **Flash writes are refused while a transmission is active** (`ConfigStore::applyAndSave`),
  extending the AVR's existing "no I2C on the bit-timing critical path"
  discipline to flash, since an ESP32 flash write briefly disables
  interrupts on both cores.

## Relationship to EasyFSK-PLUS

The original AVR/Nano firmware at
[ok2zaw/EasyFSK-PLUS](https://github.com/ok2zaw/EasyFSK-PLUS) remains the
reference implementation and is unaffected by this project. Anything here
that isn't explicitly called out above is intended to behave identically.
