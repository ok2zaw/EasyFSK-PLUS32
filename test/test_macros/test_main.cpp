#include <unity.h>

#include "Arduino.h"
#include "Macros.h"

#include <string>

SerialMock Serial; // linked in by the other sources of this env

void setUp() {}
void tearDown() {}

namespace {

bool parse(const char *json, Macros::Set &out, JsonDocument &errDoc) {
  JsonDocument in;
  deserializeJson(in, json);
  return Macros::fromJson(in.as<JsonVariantConst>(), out, errDoc.to<JsonObject>());
}

} // namespace

void test_defaults_are_valid_and_round_trip() {
  const Macros::Set d = Macros::defaults();
  TEST_ASSERT_EQUAL_UINT8(4, d.count);
  TEST_ASSERT_EQUAL_STRING("CQ", d.items[0].label);
  JsonDocument doc;
  Macros::toJson(d, doc.to<JsonObject>());
  Macros::Set back;
  JsonDocument errDoc;
  TEST_ASSERT_TRUE(Macros::fromJson(doc.as<JsonVariantConst>(), back, errDoc.to<JsonObject>()));
  TEST_ASSERT_EQUAL_UINT8(d.count, back.count);
  for (uint8_t i = 0; i < d.count; ++i) {
    TEST_ASSERT_EQUAL_STRING(d.items[i].label, back.items[i].label);
    TEST_ASSERT_EQUAL_STRING(d.items[i].text, back.items[i].text);
  }
}

void test_accepts_empty_list_and_max_length_values() {
  Macros::Set set = Macros::defaults();
  JsonDocument errDoc;
  TEST_ASSERT_TRUE(parse("{\"macros\":[]}", set, errDoc));
  TEST_ASSERT_EQUAL_UINT8(0, set.count);

  const std::string label(12, 'L'), text(100, 'T');
  const std::string json = "{\"macros\":[{\"label\":\"" + label + "\",\"text\":\"" + text + "\"}]}";
  TEST_ASSERT_TRUE(parse(json.c_str(), set, errDoc));
  TEST_ASSERT_EQUAL_STRING(label.c_str(), set.items[0].label);
  TEST_ASSERT_EQUAL_STRING(text.c_str(), set.items[0].text);
}

void test_rejects_bad_entries_without_changing_the_set() {
  Macros::Set set = Macros::defaults();
  JsonDocument errDoc;
  const std::string longText(101, 'T');
  const std::string json =
      "{\"macros\":[{\"label\":\"OK\",\"text\":\"fine\"},{\"label\":\"\",\"text\":\"" + longText + "\"}]}";
  TEST_ASSERT_FALSE(parse(json.c_str(), set, errDoc));
  TEST_ASSERT_TRUE(errDoc["macros[1].label"].is<const char *>());
  TEST_ASSERT_TRUE(errDoc["macros[1].text"].is<const char *>());
  TEST_ASSERT_EQUAL_UINT8(4, set.count); // unchanged

  JsonDocument errDoc2;
  TEST_ASSERT_FALSE(parse("{\"macros\":[{\"label\":\"X\",\"text\":\"a\\nb\"}]}", set, errDoc2));
  JsonDocument errDoc3;
  TEST_ASSERT_FALSE(parse("{\"macros\":{}}", set, errDoc3));
  TEST_ASSERT_TRUE(errDoc3["macros"].is<const char *>());
  JsonDocument errDoc4;
  TEST_ASSERT_FALSE(parse("{\"macros\":[{\"label\":5,\"text\":\"x\"}]}", set, errDoc4));
}

void test_rejects_more_than_eight() {
  std::string json = "{\"macros\":[";
  for (int i = 0; i < 9; ++i) json += std::string(i ? "," : "") + "{\"label\":\"M\",\"text\":\"x\"}";
  json += "]}";
  Macros::Set set;
  JsonDocument errDoc;
  TEST_ASSERT_FALSE(parse(json.c_str(), set, errDoc));
  TEST_ASSERT_TRUE(errDoc["macros"].is<const char *>());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_are_valid_and_round_trip);
  RUN_TEST(test_accepts_empty_list_and_max_length_values);
  RUN_TEST(test_rejects_bad_entries_without_changing_the_set);
  RUN_TEST(test_rejects_more_than_eight);
  return UNITY_END();
}
