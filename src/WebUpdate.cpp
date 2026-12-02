#include "WebUpdate.h"

#include "StatusDisplay.h"
#include "TxManager.h"

#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>
#include <Update.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <ctype.h>
#include <string.h>

namespace WebUpdate {

namespace {

constexpr const char *kTempPath = "/upload.tmp";

enum class Kind : uint8_t { None, Firmware, Web };

// One upload at a time. The async server calls the upload handler for each
// body chunk and the request handler once the body is complete, all on the
// AsyncTCP task, so no locking is needed beyond this state.
struct Upload {
  Kind kind = Kind::None;
  AsyncWebServerRequest *request = nullptr;
  bool failed = false;
  char message[96] = {};
  char target[40] = {};
  File file;
  size_t written = 0;
};
Upload s_up;

void fail(const char *message) {
  if (s_up.failed) return;
  s_up.failed = true;
  strlcpy(s_up.message, message, sizeof(s_up.message));
}

bool s_wdtOff = false;

// Flash erase/write stalls both cores' caches for tens of ms per sector;
// with the audio/decoder/FFT tasks also on core 0, IDLE0 then starves and
// the task watchdog reset the ESP mid-upload (bench 2026-12-02). The core 0
// idle watchdog is off only while a firmware image is being written.
void watchdogOff() {
  if (s_wdtOff) return;
  disableCore0WDT();
  s_wdtOff = true;
}
void watchdogOn() {
  if (!s_wdtOff) return;
  enableCore0WDT();
  s_wdtOff = false;
}

void abortUpload() {
  if (s_up.kind == Kind::Firmware && Update.isRunning()) Update.abort();
  if (s_up.kind == Kind::Firmware) watchdogOn();
  if (s_up.kind == Kind::Web) {
    if (s_up.file) s_up.file.close();
    LittleFS.remove(kTempPath);
  }
  s_up.kind = Kind::None;
  s_up.request = nullptr;
}

// Web files are plain names from data/ only (no paths), never config.json.
bool validWebName(const char *name) {
  const size_t len = strlen(name);
  if (len == 0 || len > 31 || name[0] == '.') return false;
  for (size_t i = 0; i < len; ++i) {
    const char c = name[i];
    if (!(isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_')) return false;
  }
  if (strcmp(name, "config.json") == 0 || strcmp(name, kTempPath + 1) == 0) return false;
  const char *dot = strrchr(name, '.');
  if (dot == nullptr) return false;
  return strcmp(dot, ".html") == 0 || strcmp(dot, ".js") == 0 || strcmp(dot, ".css") == 0 ||
         strcmp(dot, ".svg") == 0 || strcmp(dot, ".ico") == 0 || strcmp(dot, ".png") == 0;
}

// First chunk: claim the single upload slot and open the destination.
bool start(AsyncWebServerRequest *request, Kind kind, const String &filename) {
  if (s_up.kind != Kind::None) {
    if (s_up.request != request) {
      // A previous upload whose client vanished mid-transfer; it never
      // completed, so nothing was switched or replaced. Drop it.
      abortUpload();
    }
  }
  s_up = Upload();
  s_up.kind = kind;
  s_up.request = request;
  if (TxManager::getStatus().txActive) {
    fail("Transmitting: update refused, try again when idle.");
    return false;
  }
  if (kind == Kind::Firmware) {
    watchdogOff();
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
      fail("No OTA slot available (check partitions).");
      return false;
    }
    StatusDisplay::showStatus("OTA");
  } else {
    strlcpy(s_up.target, filename.c_str(), sizeof(s_up.target));
    if (!validWebName(s_up.target)) {
      fail("Only web files (.html .js .css .svg .ico .png) can be uploaded.");
      return false;
    }
    s_up.file = LittleFS.open(kTempPath, "w");
    if (!s_up.file) {
      fail("Cannot write to LittleFS.");
      return false;
    }
  }
  Serial.printf("Web update: %s upload '%s' started\n",
                kind == Kind::Firmware ? "firmware" : "web file", filename.c_str());
  return true;
}

void onChunk(Kind kind, AsyncWebServerRequest *request, const String &filename, size_t index,
             uint8_t *data, size_t len, bool final) {
  if (index == 0 && !start(request, kind, filename)) return;
  if (s_up.request != request || s_up.failed) return;

  if (index == 0 && kind == Kind::Firmware && len > 0 && data[0] != 0xE9) {
    fail("Not an ESP32 firmware image (use firmware.bin).");
    return;
  }
  if (len > 0) {
    if (kind == Kind::Firmware) {
      if (Update.write(data, len) != len) fail(Update.errorString());
    } else if (s_up.file.write(data, len) != len) {
      fail("LittleFS full or write error.");
    }
    s_up.written += len;
  }
  if (!final || s_up.failed) return;

  if (kind == Kind::Firmware) {
    // end(true): verifies the image and only then marks the new slot bootable.
    if (!Update.end(true)) fail(Update.errorString());
  } else {
    s_up.file.close();
    char dest[48];
    snprintf(dest, sizeof(dest), "/%s", s_up.target);
    LittleFS.remove(dest);
    if (!LittleFS.rename(kTempPath, dest)) fail("Rename failed; the old file may be missing.");
  }
}

void restartTask(void *) {
  vTaskDelay(pdMS_TO_TICKS(1500)); // let the reply reach the browser
  ESP.restart();
}

void finish(AsyncWebServerRequest *request, Kind kind) {
  bool ok = s_up.request == request && !s_up.failed && s_up.written > 0;
  const char *message = s_up.message;
  if (s_up.request != request) message = "No file received.";
  else if (!s_up.failed && s_up.written == 0) message = "Empty file.";

  char body[192];
  if (ok) {
    Serial.printf("Web update: %u bytes OK\n", static_cast<unsigned>(s_up.written));
    snprintf(body, sizeof(body), "{\"ok\":true,\"bytes\":%u,\"restart\":%s}",
             static_cast<unsigned>(s_up.written), kind == Kind::Firmware ? "true" : "false");
  } else {
    Serial.printf("Web update failed: %s\n", message);
    // message is ours (fixed strings / Update.errorString()); no quotes inside.
    snprintf(body, sizeof(body), "{\"ok\":false,\"message\":\"%s\"}", message);
    if (kind == Kind::Firmware) StatusDisplay::showStatus("OTA ERR");
  }
  if (s_up.request == request) {
    if (!ok) abortUpload();
    s_up.kind = Kind::None;
    s_up.request = nullptr;
  }
  request->send(ok ? 200 : 400, "application/json", body);
  if (ok && kind == Kind::Firmware) {
    StatusDisplay::showStatus("RESTART");
    xTaskCreate(restartTask, "OtaRestart", 2048, nullptr, 1, nullptr);
  }
}

} // namespace

void registerRoutes(AsyncWebServer &server) {
  server.on(
      "/api/update/firmware", HTTP_POST,
      [](AsyncWebServerRequest *request) { finish(request, Kind::Firmware); },
      [](AsyncWebServerRequest *request, const String &filename, size_t index, uint8_t *data,
         size_t len, bool final) {
        onChunk(Kind::Firmware, request, filename, index, data, len, final);
      });
  server.on(
      "/api/update/web", HTTP_POST,
      [](AsyncWebServerRequest *request) { finish(request, Kind::Web); },
      [](AsyncWebServerRequest *request, const String &filename, size_t index, uint8_t *data,
         size_t len, bool final) {
        onChunk(Kind::Web, request, filename, index, data, len, final);
      });
}

} // namespace WebUpdate
