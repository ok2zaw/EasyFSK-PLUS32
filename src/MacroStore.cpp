#include "MacroStore.h"

#include "Macros.h"

#include <ArduinoJson.h>
#include <AsyncJson.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>

namespace MacroStore {

namespace {

constexpr const char *kPath = "/macros.json";
constexpr const char *kTempPath = "/macros.tmp";

Macros::Set load() {
  Macros::Set set = Macros::defaults();
  File f = LittleFS.open(kPath, "r");
  if (!f) return set;
  JsonDocument doc;
  const bool parsed = deserializeJson(doc, f) == DeserializationError::Ok;
  f.close();
  JsonDocument errDoc;
  if (!parsed || !Macros::fromJson(doc.as<JsonVariantConst>(), set, errDoc.to<JsonObject>())) {
    Serial.println(F("Macros: /macros.json invalid, using defaults"));
    return Macros::defaults();
  }
  return set;
}

// Written to a temporary file first, then renamed (like /config.json), so
// a failed write never leaves a half file.
bool save(const Macros::Set &set) {
  JsonDocument doc;
  Macros::toJson(set, doc.to<JsonObject>());
  File f = LittleFS.open(kTempPath, "w");
  if (!f) return false;
  const size_t expected = measureJson(doc);
  const size_t written = serializeJson(doc, f);
  f.close();
  if (written != expected) {
    LittleFS.remove(kTempPath);
    return false;
  }
  LittleFS.remove(kPath);
  return LittleFS.rename(kTempPath, kPath);
}

void sendSet(AsyncWebServerRequest *request, const Macros::Set &set) {
  JsonDocument doc;
  JsonObject root = doc.to<JsonObject>();
  root["ok"] = true;
  Macros::toJson(set, root);
  String body;
  serializeJson(doc, body);
  request->send(200, "application/json", body);
}

} // namespace

void registerRoutes(AsyncWebServer &server) {
  server.on("/api/macros", HTTP_GET,
            [](AsyncWebServerRequest *request) { sendSet(request, load()); });
  server.on("/api/macros/reset", HTTP_POST, [](AsyncWebServerRequest *request) {
    LittleFS.remove(kPath);
    sendSet(request, Macros::defaults());
  });
  server.addHandler(new AsyncCallbackJsonWebHandler(
      "/api/macros", [](AsyncWebServerRequest *request, JsonVariant &json) {
        Macros::Set set;
        JsonDocument errDoc;
        JsonObject errors = errDoc.to<JsonObject>();
        if (!Macros::fromJson(json, set, errors)) {
          JsonDocument doc;
          doc["ok"] = false;
          doc["errors"] = errors;
          String body;
          serializeJson(doc, body);
          request->send(400, "application/json", body);
          return;
        }
        if (!save(set)) {
          request->send(500, "application/json",
                        "{\"ok\":false,\"message\":\"failed to save /macros.json\"}");
          return;
        }
        sendSet(request, set);
      }));
}

} // namespace MacroStore
