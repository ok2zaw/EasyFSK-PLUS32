# EasyFSK-PLUS32

An ESP32 port of [EasyFSK-PLUS](https://github.com/ok2zaw/EasyFSK-PLUS) — an
RTTY/FSK keyer with PTT/PA relay sequencing, a status LCD, and USB-serial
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
encoder, and an RTTY receive decoder). UART2 and
the initial Winkey/CW engine are implemented, but the physical MCP23017
`MODE_SEL_PIN` remains a stub. A separate TFT demo is hardware-verified;
its synthetic FFT and RX/TX text are not yet connected to the main app.

The agreed [TFT/MCP/shared-key integration plan](docs/tft-integration-plan.md)
removes the physical nine-LED bar, moves the encoder and TFT reset to MCP,
and shares GPIO5 between externally routed FSK/CW outputs. The GPIO table
below and `Pins.h` still describe the current main application, before this
migration. The plan includes the new J1/MCP allocation and bench criteria.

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
| `FSK_PIN` | 5 | FSK keying output (mark/space) |
| `CW_KEY_PIN` | 12 | Dedicated CW key output, active HIGH; GPIO12 is a boot strap and the external load must leave it LOW at reset |
| `PTT_PIN` | 16 | Main relay PTT, safety-critical, defaults LOW |
| `PTT_PA_PIN` | 13 | PA/amp-stage PTT, safety-critical, defaults LOW |
| `CPU_INH_PIN` | 35 | Hardware inhibit input (active LOW, **mandatory external pull-up**) |
| Encoder A / B (`ENC_A_PIN` / `ENC_B_PIN`) | 2 / 14 | Legacy definitions; encoder firmware not implemented. The new target moves A/B to MCP and uses these GPIOs for TFT. GPIO2 still drives the current firmware's RX LED. |
| `LED_RX_PIN` | 2 (current firmware) | RX indicator; confirmed hardware plan moves it to the MCP23017 before GPIO2 is used by the encoder |
| `PTT_USB_RTS_PIN` | 39 | External hardware PTT-request input (active LOW, **mandatory external pull-up**) |
| UART2 TX / RX | 15 / 36 | FSK2 at 9600/8-N-1 or Winkey CW at 1200/8-N-2; RX is input-only |
| I2C SDA / SCL (status LCD) | 32 / 33 | Moved off the ESP32 defaults — those pins are used by Ethernet |
| Ethernet | 19/21/22/25/26/27 (RMII data), 23/18 (MDC/MDIO), 17 (oscillator enable), 0 (REFCLK in) | Fixed by the ESP32 EMAC; PHY address is **1**, not the arduino-esp32 default of 0 |

See `include/Pins.h` for the full rationale. GPIO12 is used for CW only
because the external keying load is connected toward GND and must not pull
the pin HIGH during reset. GPIO12 is the ESP32 flash-voltage strap; HIGH at
reset can select 1.8V flash supply and prevent boot with 3.3V flash. Firmware
initializes the CW output LOW before other peripherals.

### Boot and input safety

`PTT_PIN`, `PTT_PA_PIN`, and `CW_KEY_PIN` are driven to their inactive
levels as the first operation in
`setup()`, before Serial, LittleFS, LCD, Ethernet, or timers are initialized.
Firmware cannot control the earlier ESP32 ROM bootloader window, so the relay
driver hardware should also provide external pull-downs on both PTT outputs.
GPIO12's internal pull-down must keep the CW output at its safe LOW strap
level until firmware takes control.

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

The build environment is pinned in `platformio.ini`: PlatformIO Espressif32
7.1.3 with Arduino-ESP32 2.0.17 and exact library versions. The current verified
release build uses 45,904 bytes of RAM (14.0%) and 971,821 bytes of its
1,966,080-byte application slot (49.4%). Hardware testing is still required.

Standalone ST7789 TFT wiring, synthetic FFT spectrum/waterfall demo,
dark/light themes, RX/TX text line and serial commands:
[`docs/tft-test.md`](docs/tft-test.md) (`pio run -e impero32_tft_test`).
This uses temporary wiring in place of I2C/UART2/encoder connections.

## Configuration

All settings (callsign, baud rate, FSK polarity, PTT/PA lead-tail timing,
network) are stored as JSON at `/config.json` on LittleFS, editable via:

- The web UI's **Configuration** tab (`http://<device-ip>/`), or
- The serial `~` configuration menu, same command letters as the AVR
  original (`0`/`1` polarity, `4`/`5`/`7` baud, `L`/`T`/`l`/`t` PTT/PA
  lead/tail, `C` callsign, `D`/`d` live LCD text, `?` show current config).

Configuration saves are transactional: firmware writes and verifies
`/config.tmp` before atomically replacing `/config.json`. A short write or
rename failure therefore leaves both the running configuration and the last
valid persisted configuration unchanged.

Radio timing, polarity, UART2 mode, and CW speed changes are applied live while
idle. Network hostname/DHCP/static-address changes are persisted immediately
but take effect after the next restart or power cycle.

The web UI also has a **Backup / Restore** tab to download/upload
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
- **Backup / Restore** — `config.json` download/upload.

## UART2: FSK2 or Winkey CW

UART2 (GPIO15 TX / GPIO36 RX) has two modes, selected by the `uart2Mode`
setting:

- **`fsk2`** — a second RTTY control input at 9600/8-N-1, with the same
  `[` / `]` / `\` convention as the main serial link.
- **`cw`** — K1EL **WinKey** host-protocol emulation at 1200/8-N-2. Logging
  software configured for a WinKeyer keys CW on the dedicated `CW_KEY_PIN`
  (GPIO12, HIGH=key down, LOW=key up), with the same PTT/PA lead-tail
  sequencing as RTTY. RTTY continues to use `FSK_PIN` (GPIO5).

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

- **FSK_PIN is toggled directly from a hardware timer ISR**, not from
  `loop()`/task context — removes any dependency on scheduling latency,
  which matters once LAN/web traffic is competing for CPU. The ISR plays
  back Baudot symbols that a separate task (`TxManager`) computes and
  queues about one character-period ahead of time — at RTTY speeds
  (93–154ms/char) that's enormous slack for a ~2-4ms LCD write, so the
  live status LCD text is genuinely live with zero timing cost.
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
