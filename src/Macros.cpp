#include "Macros.h"

#include <stdio.h>
#include <string.h>

namespace Macros {

namespace {

void put(Set &set, const char *label, const char *text) {
  Macro &m = set.items[set.count++];
  strncpy(m.label, label, LABEL_MAX);
  strncpy(m.text, text, TEXT_MAX);
}

bool printable(const char *s) {
  for (; *s; ++s) {
    if (*s < 0x20 || *s > 0x7E) return false;
  }
  return true;
}

} // namespace

Set defaults() {
  Set set;
  put(set, "CQ", "CQ CQ CQ DE {CALL} {CALL} {CALL} PSE K");
  put(set, "QRZ?", "QRZ? DE {CALL} K");
  put(set, "599", "TU UR 599 599 BK");
  put(set, "73", "TU 73 DE {CALL} SK");
  return set;
}

bool fromJson(JsonVariantConst in, Set &out, JsonObject errors) {
  JsonVariantConst list = in["macros"];
  if (!list.is<JsonArrayConst>()) {
    errors["macros"] = "must be an array";
    return false;
  }
  JsonArrayConst array = list.as<JsonArrayConst>();
  if (array.size() > MAX_COUNT) {
    errors["macros"] = "at most 8 macros";
    return false;
  }
  Set result;
  bool ok = true;
  uint8_t index = 0;
  for (JsonVariantConst item : array) {
    char key[24];
    const char *label = item["label"].is<const char *>() ? item["label"].as<const char *>() : nullptr;
    const char *text = item["text"].is<const char *>() ? item["text"].as<const char *>() : nullptr;
    const size_t labelLen = label != nullptr ? strlen(label) : 0;
    const size_t textLen = text != nullptr ? strlen(text) : 0;
    if (labelLen == 0 || labelLen > LABEL_MAX || !printable(label)) {
      snprintf(key, sizeof(key), "macros[%u].label", static_cast<unsigned>(index));
      errors[key] = "1-12 printable characters";
      ok = false;
    }
    if (textLen == 0 || textLen > TEXT_MAX || !printable(text)) {
      snprintf(key, sizeof(key), "macros[%u].text", static_cast<unsigned>(index));
      errors[key] = "1-100 printable characters";
      ok = false;
    }
    if (ok) put(result, label, text);
    index++;
  }
  if (ok) out = result;
  return ok;
}

void toJson(const Set &set, JsonObject out) {
  JsonArray list = out["macros"].to<JsonArray>();
  for (uint8_t i = 0; i < set.count; ++i) {
    JsonObject m = list.add<JsonObject>();
    m["label"] = static_cast<const char *>(set.items[i].label);
    m["text"] = static_cast<const char *>(set.items[i].text);
  }
}

} // namespace Macros
