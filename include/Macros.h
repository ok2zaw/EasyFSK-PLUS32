#pragma once

#include <ArduinoJson.h>
#include <stdint.h>

// ---------------------------------------------------------------------------
// Transmit macros (web buttons; later the encoder menu): up to 8 entries of
// a short label and a text. "{CALL}" in the text is replaced by the own
// callsign (config "callsign") when sending. Stored in /macros.json,
// separate from /config.json (Config is copied often and kept small).
//
// JSON: {"macros": [{"label": "CQ", "text": "CQ CQ DE {CALL} K"}, ...]}
// This part is plain C++ + ArduinoJson (host-tested); MacroStore.cpp does
// the LittleFS I/O and the web routes.
// ---------------------------------------------------------------------------

namespace Macros {

constexpr uint8_t MAX_COUNT = 8;
constexpr uint8_t LABEL_MAX = 12;
constexpr uint8_t TEXT_MAX = 100; // expanded text must fit one 120-char send

struct Macro {
  char label[LABEL_MAX + 1] = "";
  char text[TEXT_MAX + 1] = "";
};

struct Set {
  uint8_t count = 0;
  Macro items[MAX_COUNT];
};

Set defaults();

// Strict: the whole set is rejected on any error (errors["macros"] or
// errors["macros[i].label|text"]). Labels 1..12 and texts 1..100 printable
// ASCII characters.
bool fromJson(JsonVariantConst in, Set &out, JsonObject errors);
void toJson(const Set &set, JsonObject out);

} // namespace Macros
