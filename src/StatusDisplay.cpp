#include "StatusDisplay.h"

#include "AdcMonitor.h"
#include "McpIo.h"
#include "Pins.h"
#include "TxManager.h"
#include "Version.h"

#include <Adafruit_ST7789.h>
#include <ETH.h>
#include <SPI.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <cstring>

namespace StatusDisplay {

namespace {

// --- Events (producer side: any task; consumer: display task only) --------

enum class EventType : uint8_t { Splash, Status, Header, NewLine, TxChar };

struct Event {
  EventType type;
  uint8_t ch;
  bool markHigh;
  uint16_t leadMs;
  uint16_t tailMs;
  char text[32];  // splash firmware version / status / callsign
  char label[8];  // splash callsign / TX source label
};

constexpr UBaseType_t QUEUE_DEPTH = 64;
QueueHandle_t s_queue = nullptr;
volatile uint32_t s_dropped = 0;

void post(const Event &event) {
  if (s_queue == nullptr) return;
  if (xQueueSend(s_queue, &event, 0) != pdTRUE) s_dropped++;
}

void copyText(char *dst, size_t size, const char *src) {
  if (src == nullptr) src = "";
  strncpy(dst, src, size - 1);
  dst[size - 1] = '\0';
}

// --- Panel -----------------------------------------------------------------

// Dedicated write-only SPI bus (HSPI peripheral, GPIO-matrix pins).
SPIClass s_spi(HSPI);

// ST7789::init() calls the virtual begin() with its own default clock;
// override it so the init commands also use the verified 4 MHz.
class Panel : public Adafruit_ST7789 {
 public:
  Panel() : Adafruit_ST7789(&s_spi, TFT_CS_PIN, TFT_DC_PIN, -1) {}
  void begin(uint32_t = 0) override { Adafruit_ST7789::begin(TFT_SPI_HZ); }
};

Panel s_tft;

// --- Layout and colours (dark theme) ---------------------------------------

constexpr int16_t W = 320;
constexpr int16_t H = 240;

constexpr uint16_t C_BG = 0x0000;
constexpr uint16_t C_PANEL = 0x18E3;  // dark grey
constexpr uint16_t C_TEXT = 0xFFFF;
constexpr uint16_t C_DIM = 0x8410;    // mid grey
constexpr uint16_t C_ACCENT = 0x07FF; // cyan
constexpr uint16_t C_RX = 0x03E0;     // dark green
constexpr uint16_t C_TX = 0xB800;     // red
constexpr uint16_t C_WARN = 0xFC00;   // orange
constexpr uint16_t C_ERR = 0xA014;    // magenta
constexpr uint16_t C_LVL_OK = 0x07E0;
constexpr uint16_t C_LVL_HI = 0xFFE0;
constexpr uint16_t C_LVL_CLIP = 0xF800;

constexpr int16_t HEADER_H = 28;
constexpr int16_t BADGE_X = 6, BADGE_Y = 34, BADGE_W = 196, BADGE_H = 62;
constexpr int16_t INFO_X = 210, INFO_W = W - INFO_X - 6;
constexpr int16_t LVL_Y = 104, LVL_X = 52, LVL_W = 212, LVL_H = 14;
constexpr int16_t TEXT_LABEL_Y = 128;
constexpr int16_t TEXT_Y = 140, TEXT_PITCH = 19;
constexpr int16_t FOOTER_Y = 222;

constexpr uint8_t TEXT_LINES = 4;
constexpr uint8_t TEXT_COLS = 26; // size-2 font: 12 px per character

// --- Display model (display task only) ---------------------------------------

char s_callsign[8] = "";
char s_source[8] = "";
bool s_markKnown = false;
bool s_markHigh = true;
char s_status[12] = "RX";
uint32_t s_errorUntilMs = 0;
char s_lines[TEXT_LINES][TEXT_COLS + 1] = {};
uint8_t s_line = 0;
uint8_t s_col = 0;

uint8_t s_levelPx = 0;
uint32_t s_clipEvents = 0;
uint32_t s_clipUntilMs = 0;
bool s_clipShown = false;
uint32_t s_statusRevision = UINT32_MAX;
uint16_t s_pendingShown = UINT16_MAX;
char s_netShown[24] = "";

// --- Drawing helpers ---------------------------------------------------------

void printAt(int16_t x, int16_t y, const char *text, uint16_t fg, uint16_t bg, uint8_t size) {
  s_tft.setTextSize(size);
  s_tft.setTextColor(fg, bg);
  s_tft.setCursor(x, y);
  s_tft.print(text);
}

int16_t textWidth(const char *text, uint8_t size) {
  return static_cast<int16_t>(strlen(text) * 6 * size);
}

uint16_t statusColor(const char *status) {
  if (strcmp(status, "TX") == 0) return C_TX;
  if (strcmp(status, "INHIBIT") == 0) return C_WARN;
  if (strcmp(status, "RX") == 0) return C_RX;
  return C_ERR;
}

void drawHeader() {
  s_tft.fillRect(0, 0, W, HEADER_H, C_PANEL);
  printAt(6, 6, s_callsign[0] != '\0' ? s_callsign : "------", C_TEXT, C_PANEL, 2);
  printAt(110, 6, s_source[0] != '\0' ? s_source : "READY", C_ACCENT, C_PANEL, 2);
  const char *pol = !s_markKnown ? "" : (s_markHigh ? "MARK H" : "MARK L");
  printAt(W - 6 - textWidth(pol, 2), 6, pol, C_DIM, C_PANEL, 2);
}

void drawBadge() {
  const uint16_t color = statusColor(s_status);
  s_tft.fillRoundRect(BADGE_X, BADGE_Y, BADGE_W, BADGE_H, 8, color);
  const uint8_t size = strlen(s_status) <= 3 ? 5 : 4;
  const int16_t tw = textWidth(s_status, size);
  const int16_t th = 8 * size;
  printAt(BADGE_X + (BADGE_W - tw) / 2, BADGE_Y + (BADGE_H - th) / 2 + 1, s_status, C_TEXT,
          color, size);
}

void drawPending(uint16_t pending) {
  s_tft.fillRect(INFO_X, BADGE_Y + 22, INFO_W, 24, C_BG);
  char buf[8];
  snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(pending));
  printAt(INFO_X, BADGE_Y + 24, buf, pending ? C_TEXT : C_DIM, C_BG, 3);
}

uint16_t levelColorAt(int16_t px) {
  if (px >= LVL_W * 9 / 10) return C_LVL_CLIP;
  if (px >= LVL_W * 7 / 10) return C_LVL_HI;
  return C_LVL_OK;
}

// Draws only the part of the bar that changed, split at the colour zones.
void drawLevel(uint8_t newPx) {
  const int16_t from = s_levelPx < newPx ? s_levelPx : newPx;
  const int16_t to = s_levelPx < newPx ? newPx : s_levelPx;
  const bool growing = newPx > s_levelPx;
  int16_t x = from;
  while (x < to) {
    int16_t zoneEnd = x < LVL_W * 7 / 10 ? LVL_W * 7 / 10 : (x < LVL_W * 9 / 10 ? LVL_W * 9 / 10 : LVL_W);
    if (zoneEnd > to) zoneEnd = to;
    s_tft.fillRect(LVL_X + 1 + x, LVL_Y + 1, zoneEnd - x, LVL_H - 2,
                   growing ? levelColorAt(x) : C_BG);
    x = zoneEnd;
  }
  s_levelPx = newPx;
}

void drawClip(bool show) {
  const int16_t x = LVL_X + LVL_W + 8;
  s_tft.fillRect(x, LVL_Y, W - x - 4, LVL_H, show ? C_LVL_CLIP : C_BG);
  if (show) printAt(x + 6, LVL_Y + 4, "CLIP", C_TEXT, C_LVL_CLIP, 1);
  s_clipShown = show;
}

void drawTextLine(uint8_t line) {
  const int16_t y = TEXT_Y + line * TEXT_PITCH;
  s_tft.fillRect(0, y, W, 16, C_BG);
  printAt(4, y, s_lines[line], line == s_line ? C_TEXT : C_DIM, C_BG, 2);
}

void drawFooter(const char *net) {
  s_tft.fillRect(0, FOOTER_Y, W, H - FOOTER_Y, C_PANEL);
  printAt(6, FOOTER_Y + 6, net, C_TEXT, C_PANEL, 1);
  const char *ver = FW_VERSION_SHORT;
  printAt(W - 6 - textWidth(ver, 1), FOOTER_Y + 6, ver, C_DIM, C_PANEL, 1);
}

void drawMainScreen() {
  s_tft.fillScreen(C_BG);
  drawHeader();
  drawBadge();
  printAt(INFO_X, BADGE_Y + 4, "TX BUFFER", C_DIM, C_BG, 1);
  s_pendingShown = UINT16_MAX;
  printAt(6, LVL_Y + 4, "RX LVL", C_DIM, C_BG, 1);
  s_tft.drawRect(LVL_X, LVL_Y, LVL_W + 2, LVL_H, C_DIM);
  s_levelPx = 0;
  s_clipShown = false;
  printAt(6, TEXT_LABEL_Y, "TX TEXT", C_DIM, C_BG, 1);
  s_tft.drawFastHLine(52, TEXT_LABEL_Y + 3, W - 58, C_PANEL);
  for (uint8_t i = 0; i < TEXT_LINES; ++i) drawTextLine(i);
  s_netShown[0] = '\0';
  drawFooter("LAN ...");
  s_statusRevision = UINT32_MAX;
}

void drawSplash(const Event &e) {
  s_tft.fillScreen(C_BG);
  printAt(40, 40, "EasyFSK-PLUS32", C_ACCENT, C_BG, 2);
  printAt(40, 70, e.label[0] != '\0' ? e.label : "by QRO.CZ", C_TEXT, C_BG, 3);
  printAt(40, 120, e.text, C_DIM, C_BG, 1);
  char buf[40];
  snprintf(buf, sizeof(buf), "PTT lead %u ms", static_cast<unsigned>(e.leadMs));
  printAt(40, 150, buf, C_TEXT, C_BG, 2);
  snprintf(buf, sizeof(buf), "PTT tail %u ms", static_cast<unsigned>(e.tailMs));
  printAt(40, 174, buf, C_TEXT, C_BG, 2);
}

// --- Text model --------------------------------------------------------------

void newLine() {
  if (s_col == 0) return; // already at the start of an empty line
  const uint8_t previous = s_line;
  s_col = 0;
  if (s_line + 1 < TEXT_LINES) {
    s_line++;
    s_lines[s_line][0] = '\0';
    drawTextLine(previous); // dims the finished line
    drawTextLine(s_line);
    return;
  }
  // Scroll: oldest line goes, every line moves up by one.
  for (uint8_t i = 0; i + 1 < TEXT_LINES; ++i) memcpy(s_lines[i], s_lines[i + 1], TEXT_COLS + 1);
  s_lines[TEXT_LINES - 1][0] = '\0';
  for (uint8_t i = 0; i < TEXT_LINES; ++i) drawTextLine(i);
}

void appendChar(uint8_t c) {
  if (c == '\r' || c == '\n') {
    if (s_col == 0 || s_lines[s_line][s_col - 1] == ' ') return;
    c = ' ';
  }
  if (c < 0x20 || c > 0x7E) return;
  if (s_col >= TEXT_COLS) newLine();
  s_lines[s_line][s_col] = static_cast<char>(c);
  s_lines[s_line][s_col + 1] = '\0';
  s_tft.drawChar(4 + s_col * 12, TEXT_Y + s_line * TEXT_PITCH, static_cast<char>(c), C_TEXT,
                 C_BG, 2);
  s_col++;
}

void handle(const Event &e) {
  switch (e.type) {
    case EventType::Splash:
      copyText(s_callsign, sizeof(s_callsign), e.label);
      drawSplash(e);
      vTaskDelay(pdMS_TO_TICKS(2000)); // only this task waits; setup() goes on
      drawMainScreen();
      break;
    case EventType::Status:
      copyText(s_status, sizeof(s_status), e.text);
      // Error messages are transient; pollTxStatus() restores the real state.
      s_errorUntilMs = statusColor(s_status) == C_ERR ? millis() + 3000 : 0;
      drawBadge();
      break;
    case EventType::Header:
      copyText(s_callsign, sizeof(s_callsign), e.text);
      copyText(s_source, sizeof(s_source), e.label);
      s_markKnown = true;
      s_markHigh = e.markHigh;
      copyText(s_status, sizeof(s_status), "TX");
      drawHeader();
      drawBadge();
      break;
    case EventType::NewLine:
      newLine();
      break;
    case EventType::TxChar:
      appendChar(e.ch);
      break;
  }
}

// --- Polled values -------------------------------------------------------------

void pollLevel(uint32_t nowMs) {
  const AdcMonitor::Snapshot snap = AdcMonitor::getSnapshotPeek();
  const bool fresh = snap.valid && (nowMs - snap.updatedAtMs) < 1000;
  const uint8_t px = fresh ? static_cast<uint8_t>((static_cast<uint16_t>(snap.levelPct) * LVL_W) / 100) : 0;
  if (px != s_levelPx) drawLevel(px > LVL_W ? LVL_W : px);

  if (snap.clipEvents != s_clipEvents) {
    s_clipEvents = snap.clipEvents;
    s_clipUntilMs = nowMs + 1000;
  }
  const bool clip = static_cast<int32_t>(s_clipUntilMs - nowMs) > 0;
  if (clip != s_clipShown) drawClip(clip);
}

void pollTxStatus() {
  const TxManager::Status st = TxManager::getStatus();
  if (s_errorUntilMs != 0 && static_cast<int32_t>(millis() - s_errorUntilMs) >= 0) {
    s_errorUntilMs = 0;
    copyText(s_status, sizeof(s_status),
             st.inhibited ? "INHIBIT" : (st.pttActive ? "TX" : "RX"));
    drawBadge();
  }
  if (st.revision == s_statusRevision) return;
  s_statusRevision = st.revision;
  if (st.bufferPending != s_pendingShown) {
    s_pendingShown = st.bufferPending;
    drawPending(st.bufferPending);
  }
}

void pollNetwork() {
  char net[24];
  if (!ETH.linkUp()) {
    copyText(net, sizeof(net), "LAN down");
  } else {
    const IPAddress ip = ETH.localIP();
    if (ip == IPAddress(0, 0, 0, 0)) {
      copyText(net, sizeof(net), "LAN up, no IP");
    } else {
      snprintf(net, sizeof(net), "LAN %u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    }
  }
  if (strcmp(net, s_netShown) == 0) return;
  copyText(s_netShown, sizeof(s_netShown), net);
  drawFooter(net);
}

// --- Task ----------------------------------------------------------------------

void resetPanel() {
#ifdef TFT_RST_GPIO
  digitalWrite(TFT_RST_GPIO, HIGH);
  pinMode(TFT_RST_GPIO, OUTPUT);
  vTaskDelay(pdMS_TO_TICKS(20));
  digitalWrite(TFT_RST_GPIO, LOW);
  vTaskDelay(pdMS_TO_TICKS(20));
  digitalWrite(TFT_RST_GPIO, HIGH);
  vTaskDelay(pdMS_TO_TICKS(150));
  return;
#endif
  // TFT RST is on MCP GPA7. Without the MCP, init() still sends SWRESET.
  constexpr uint16_t rst = static_cast<uint16_t>(1u << MCP_TFT_RST);
  if (McpIo::writeOutputs(rst, 0, 100)) {
    vTaskDelay(pdMS_TO_TICKS(20));
    McpIo::writeOutputs(rst, rst, 100);
  } else {
    Serial.println(F("TFT: reset via MCP23017 failed; using software reset"));
  }
  vTaskDelay(pdMS_TO_TICKS(150));
}

void initPanel() {
  s_spi.begin(TFT_SCK_PIN, -1, TFT_MOSI_PIN, -1);
  s_tft.init(TFT_PANEL_WIDTH, TFT_PANEL_HEIGHT, SPI_MODE3);
  // Same settling sequence as the verified standalone test (docs/tft-test.md).
  s_tft.enableDisplay(false);
  s_tft.enableSleep(false);
  vTaskDelay(pdMS_TO_TICKS(150));
  s_tft.setRotation(TFT_ROTATION);
  s_tft.invertDisplay(TFT_INVERT);
  s_tft.setTextWrap(false);
  s_tft.fillScreen(C_BG);
  s_tft.enableDisplay(true);
  vTaskDelay(pdMS_TO_TICKS(150));
}

void displayTask(void *) {
  vTaskDelay(pdMS_TO_TICKS(250)); // supply settling before the panel reset
  resetPanel();
  initPanel();
  drawMainScreen();

  uint32_t lastFastMs = 0;
  uint32_t lastSlowMs = 0;
  for (;;) {
    Event e;
    if (xQueueReceive(s_queue, &e, pdMS_TO_TICKS(40)) == pdTRUE) {
      handle(e);
      // Drain a burst before spending time on polled values.
      while (xQueueReceive(s_queue, &e, 0) == pdTRUE) handle(e);
    }
    const uint32_t now = millis();
    if (now - lastFastMs >= 100) {
      lastFastMs = now;
      pollLevel(now);
      pollTxStatus();
    }
    if (now - lastSlowMs >= 1000) {
      lastSlowMs = now;
      pollNetwork();
    }
  }
}

} // namespace

void begin() {
  if (s_queue != nullptr) return;
  s_queue = xQueueCreate(QUEUE_DEPTH, sizeof(Event));
  if (s_queue == nullptr) {
    Serial.println(F("TFT: event queue allocation failed; display disabled"));
    return;
  }
  // Core 0, priority 1: below TxManager (core 1), the serial pollers and the
  // MCP service task. Drawing time never affects keying.
  if (xTaskCreatePinnedToCore(displayTask, "Display", 4096, nullptr, 1, nullptr, 0) != pdPASS) {
    Serial.println(F("TFT: display task creation failed; display disabled"));
    vQueueDelete(s_queue);
    s_queue = nullptr;
  }
}

void showSplash(const char *callsign, const char *fwVersion, uint16_t pttLeadMs,
                 uint16_t pttTailMs) {
  Event e{};
  e.type = EventType::Splash;
  copyText(e.text, sizeof(e.text), fwVersion);
  copyText(e.label, sizeof(e.label), callsign);
  e.leadMs = pttLeadMs;
  e.tailMs = pttTailMs;
  post(e);
}

void showStatus(const char *status) {
  Event e{};
  e.type = EventType::Status;
  copyText(e.text, sizeof(e.text), status);
  post(e);
}

void refreshLine1(const char *callsign, const char *sourceLabel, bool markHigh) {
  Event e{};
  e.type = EventType::Header;
  copyText(e.text, sizeof(e.text), callsign);
  copyText(e.label, sizeof(e.label), sourceLabel);
  e.markHigh = markHigh;
  post(e);
}

void resetTxLine() {
  Event e{};
  e.type = EventType::NewLine;
  post(e);
}

void appendTxChar(uint8_t asciiByte) {
  Event e{};
  e.type = EventType::TxChar;
  e.ch = asciiByte;
  post(e);
}

uint32_t droppedEvents() { return s_dropped; }

} // namespace StatusDisplay
