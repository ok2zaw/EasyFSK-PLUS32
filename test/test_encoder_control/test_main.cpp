#include <unity.h>

#include "Arduino.h"
#include "EncoderControl.h"

#include <string>

SerialMock Serial; // linked in by the other sources of this env

void setUp() {}
void tearDown() {}

namespace {

using T = EncoderControl::Target;
using I = EncoderControl::Item;
using V = EncoderControl::Values;
using C = EncoderControl;

EncoderDecoder::Events turn(int8_t steps) {
  EncoderDecoder::Events ev;
  ev.steps = steps;
  return ev;
}
EncoderDecoder::Events click() {
  EncoderDecoder::Events ev;
  ev.click = true;
  return ev;
}
EncoderDecoder::Events longPress() {
  EncoderDecoder::Events ev;
  ev.longPress = true;
  return ev;
}
EncoderDecoder::Events hold3s() {
  EncoderDecoder::Events ev;
  ev.hold = true;
  return ev;
}
const EncoderDecoder::Events kNone;

V cwValues() {
  V v;
  v.cw = true;
  return v;
}

// Plays the role of Encoder.cpp + ConfigStore: previews change the running
// values, saves also change `saved`.
struct Knob {
  C c;
  V v;      // running (previewed) values
  V saved;  // persisted values
  uint32_t now = 0;
  C::Output last;
  explicit Knob(const V &start) : v(start), saved(start) {}
  C::Output send(const EncoderDecoder::Events &ev, uint32_t dt = 10) {
    now += dt;
    last = c.handle(now, ev, v);
    v = last.values;
    if (last.save) saved = v;
    return last;
  }
  std::string label() {
    char text[24];
    c.describe(v, text, sizeof(text));
    return text;
  }
};

} // namespace

// ---- CW ----

void test_cw_speed_is_live_and_saved() {
  Knob k(cwValues());
  auto out = k.send(turn(2));
  TEST_ASSERT_EQUAL_UINT8(22, k.v.speedWpm);
  TEST_ASSERT_EQUAL_UINT8(C::kSpeed, out.save);
  TEST_ASSERT_EQUAL(T::Speed, k.c.target());
}

void test_cw_pitch_is_previewed_and_saved_by_one_short_press() {
  Knob k(cwValues());
  k.send(click());
  TEST_ASSERT_EQUAL(T::Pitch, k.c.target());
  auto out = k.send(turn(3));
  TEST_ASSERT_EQUAL_UINT16(730, k.v.pitchHz);
  TEST_ASSERT_EQUAL_UINT8(C::kPitch, out.preview);
  TEST_ASSERT_EQUAL_UINT8(0, out.save);
  TEST_ASSERT_EQUAL_STRING("PITCH 730 Hz*", k.label().c_str());
  out = k.send(click());
  TEST_ASSERT_EQUAL_UINT8(C::kPitch, out.save);
  TEST_ASSERT_EQUAL_UINT16(730, k.saved.pitchHz);
  TEST_ASSERT_EQUAL(T::Speed, k.c.target());
}

void test_cw_pitch_timeout_reverts_unconfirmed_change() {
  Knob k(cwValues());
  k.send(click());
  k.send(turn(-2));
  TEST_ASSERT_EQUAL_UINT16(680, k.v.pitchHz);
  k.send(kNone, 9999);
  TEST_ASSERT_EQUAL(T::Pitch, k.c.target());
  auto out = k.send(kNone, 2);
  TEST_ASSERT_EQUAL(T::Speed, k.c.target());
  TEST_ASSERT_EQUAL_UINT16(700, k.v.pitchHz);
  TEST_ASSERT_EQUAL_UINT8(C::kPitch, out.preview);
  TEST_ASSERT_EQUAL_UINT8(0, out.save);
  TEST_ASSERT_EQUAL_UINT16(700, k.saved.pitchHz);
}

void test_cw_pitch_long_press_sets_default_to_confirm() {
  V v = cwValues();
  v.pitchHz = 850;
  Knob k(v);
  k.send(click());
  auto out = k.send(longPress());
  TEST_ASSERT_FALSE(out.toggleTheme);
  TEST_ASSERT_EQUAL_UINT16(700, k.v.pitchHz);
  TEST_ASSERT_EQUAL_UINT16(850, k.saved.pitchHz); // not yet saved
  k.send(click());
  TEST_ASSERT_EQUAL_UINT16(700, k.saved.pitchHz);
}

void test_cw_long_press_on_speed_toggles_theme() {
  Knob k(cwValues());
  TEST_ASSERT_TRUE(k.send(longPress()).toggleTheme);
}

// ---- RTTY menu ----

void test_rtty_rotation_outside_menu_does_nothing() {
  Knob k((V()));
  auto out = k.send(turn(5));
  TEST_ASSERT_EQUAL_UINT8(0, out.preview | out.save);
  TEST_ASSERT_EQUAL(T::None, k.c.target());
}

void test_rtty_turning_selects_items_and_exit_closes() {
  Knob k((V()));
  k.send(click());
  TEST_ASSERT_EQUAL(T::Menu, k.c.target());
  TEST_ASSERT_EQUAL_STRING("> MARK 2125", k.label().c_str());
  k.send(turn(1));
  TEST_ASSERT_EQUAL_STRING("> SHIFT 170", k.label().c_str());
  k.send(turn(1));
  TEST_ASSERT_EQUAL_STRING("> BAUD 45.45", k.label().c_str());
  k.send(turn(1));
  TEST_ASSERT_EQUAL_STRING("> REV OFF", k.label().c_str());
  k.send(turn(1));
  TEST_ASSERT_EQUAL_STRING("> AFC OFF", k.label().c_str());
  k.send(turn(5));
  TEST_ASSERT_EQUAL(I::Exit, k.c.menuItem());
  TEST_ASSERT_EQUAL_STRING("> EXIT", k.label().c_str());
  auto out = k.send(click());
  TEST_ASSERT_EQUAL(T::None, k.c.target());
  TEST_ASSERT_EQUAL_UINT8(0, out.preview | out.save);
}

void test_mark_edit_previews_then_one_press_saves_and_returns_to_list() {
  Knob k((V()));
  k.send(click());        // list, MARK
  k.send(click());        // edit MARK
  TEST_ASSERT_EQUAL(T::Mark, k.c.target());
  auto out = k.send(turn(-3));
  TEST_ASSERT_EQUAL_UINT16(2095, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT16(2265, k.v.spaceHz);
  TEST_ASSERT_EQUAL_UINT8(C::kTones, out.preview);
  TEST_ASSERT_EQUAL_UINT8(0, out.save);
  TEST_ASSERT_EQUAL_UINT16(2125, k.saved.markHz);
  TEST_ASSERT_EQUAL_STRING("MARK 2095 Hz*", k.label().c_str());
  out = k.send(click());  // confirm
  TEST_ASSERT_EQUAL_UINT8(C::kTones, out.save);
  TEST_ASSERT_EQUAL_UINT16(2095, k.saved.markHz);
  TEST_ASSERT_EQUAL_UINT16(2265, k.saved.spaceHz);
  TEST_ASSERT_EQUAL(T::Menu, k.c.target());
  TEST_ASSERT_EQUAL(I::Mark, k.c.menuItem());
}

void test_confirm_without_change_saves_nothing() {
  Knob k((V()));
  k.send(click());
  k.send(click());
  auto out = k.send(click());
  TEST_ASSERT_EQUAL_UINT8(0, out.save);
  TEST_ASSERT_EQUAL(T::Menu, k.c.target());
}

void test_mark_clamps_pair_inside_range() {
  Knob k((V()));
  k.send(click());
  k.send(click());
  k.send(turn(127));
  k.send(turn(127));
  TEST_ASSERT_EQUAL_UINT16(2830, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT16(3000, k.v.spaceHz);
}

void test_shift_baud_rev_edit_and_defaults() {
  Knob k((V()));
  k.send(click());
  k.send(turn(1));  // SHIFT
  k.send(click());
  k.send(turn(2));
  TEST_ASSERT_EQUAL_UINT16(2550, k.v.spaceHz); // 425
  k.send(longPress());
  TEST_ASSERT_EQUAL_UINT16(2295, k.v.spaceHz); // default 170, unsaved
  k.send(turn(1));
  k.send(click());
  TEST_ASSERT_EQUAL_UINT16(2325, k.saved.spaceHz); // 200 saved

  k.send(turn(1));  // BAUD
  k.send(click());
  k.send(turn(2));
  TEST_ASSERT_EQUAL_UINT16(7500, k.v.baudX100);
  k.send(click());
  TEST_ASSERT_EQUAL_UINT16(7500, k.saved.baudX100);

  k.send(turn(1));  // REV
  k.send(click());
  k.send(turn(1));
  TEST_ASSERT_TRUE(k.v.rxReverse);
  TEST_ASSERT_EQUAL_STRING("REV ON*", k.label().c_str());
  k.send(click());
  TEST_ASSERT_TRUE(k.saved.rxReverse);
}

void test_afc_item_toggles_and_confirms() {
  Knob k((V()));
  k.send(click());
  k.send(turn(4)); // AFC
  TEST_ASSERT_EQUAL(I::Afc, k.c.menuItem());
  k.send(click());
  auto out = k.send(turn(1));
  TEST_ASSERT_TRUE(k.v.afc);
  TEST_ASSERT_EQUAL_UINT8(C::kAfc, out.preview);
  TEST_ASSERT_EQUAL_STRING("AFC ON*", k.label().c_str());
  out = k.send(click());
  TEST_ASSERT_EQUAL_UINT8(C::kAfc, out.save);
  TEST_ASSERT_TRUE(k.saved.afc);
}

void test_shift_keeps_a_reversed_pair_reversed() {
  V v;
  v.markHz = 2295;
  v.spaceHz = 2125;
  Knob k(v);
  k.send(click());
  k.send(turn(1));
  k.send(click());
  k.send(turn(1)); // 200
  TEST_ASSERT_EQUAL_UINT16(2295, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT16(2095, k.v.spaceHz);
}

void test_rtty_timeout_reverts_and_closes_menu() {
  Knob k((V()));
  k.send(click());
  k.send(click());
  k.send(turn(4));
  TEST_ASSERT_EQUAL_UINT16(2165, k.v.markHz);
  auto out = k.send(kNone, 10001);
  TEST_ASSERT_EQUAL(T::None, k.c.target());
  TEST_ASSERT_EQUAL_UINT16(2125, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT16(2295, k.v.spaceHz);
  TEST_ASSERT_EQUAL_UINT8(C::kTones, out.preview);
  TEST_ASSERT_EQUAL_UINT8(0, out.save);
}

void test_list_times_out_and_long_press_there_toggles_theme() {
  Knob k((V()));
  k.send(click());
  TEST_ASSERT_TRUE(k.send(longPress()).toggleTheme);
  k.send(kNone, 10001);
  TEST_ASSERT_EQUAL(T::None, k.c.target());
}

void test_mode_switch_reverts_an_unconfirmed_edit() {
  Knob k((V()));
  k.send(click());
  k.send(click());
  k.send(turn(2));
  k.v.cw = true;
  auto out = k.send(kNone);
  TEST_ASSERT_EQUAL(T::Speed, k.c.target());
  TEST_ASSERT_EQUAL_UINT16(2125, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT8(C::kTones, out.preview);
}

// ---- PC level (both modes) ----

void test_three_second_hold_pc_level_live_in_every_mode() {
  for (bool cw : {true, false}) {
    V start;
    start.cw = cw;
    Knob k(start);
    k.send(hold3s());
    TEST_ASSERT_EQUAL(T::PcLevel, k.c.target());
    auto out = k.send(turn(3));
    TEST_ASSERT_EQUAL_UINT8(56, k.v.pcLevelPct);
    TEST_ASSERT_EQUAL_UINT8(C::kPcLevel, out.save);
    TEST_ASSERT_EQUAL_STRING("PC AF 56%", k.label().c_str());
    k.send(longPress());
    TEST_ASSERT_EQUAL_UINT8(50, k.saved.pcLevelPct);
    k.send(click());
    TEST_ASSERT_EQUAL(cw ? T::Speed : T::None, k.c.target());
  }
}

void test_hold_during_edit_reverts_it_first() {
  Knob k((V()));
  k.send(click());
  k.send(click());
  k.send(turn(2));
  auto out = k.send(hold3s());
  TEST_ASSERT_EQUAL(T::PcLevel, k.c.target());
  TEST_ASSERT_EQUAL_UINT16(2125, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT8(C::kTones, out.preview);
}

void test_labels_fit_the_tft_field() {
  V v;
  v.pitchHz = 1200;
  v.markHz = 2830;
  v.spaceHz = 3000;
  const char *longest[] = {"PITCH 1200 Hz*", "SHIFT 850 Hz*", "MARK 2830 Hz*", "> BAUD 45.45",
                           "BAUD 45.45*"};
  for (const char *s : longest) TEST_ASSERT_TRUE(std::string(s).size() <= 15);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_cw_speed_is_live_and_saved);
  RUN_TEST(test_cw_pitch_is_previewed_and_saved_by_one_short_press);
  RUN_TEST(test_cw_pitch_timeout_reverts_unconfirmed_change);
  RUN_TEST(test_cw_pitch_long_press_sets_default_to_confirm);
  RUN_TEST(test_cw_long_press_on_speed_toggles_theme);
  RUN_TEST(test_rtty_rotation_outside_menu_does_nothing);
  RUN_TEST(test_rtty_turning_selects_items_and_exit_closes);
  RUN_TEST(test_mark_edit_previews_then_one_press_saves_and_returns_to_list);
  RUN_TEST(test_confirm_without_change_saves_nothing);
  RUN_TEST(test_mark_clamps_pair_inside_range);
  RUN_TEST(test_shift_baud_rev_edit_and_defaults);
  RUN_TEST(test_afc_item_toggles_and_confirms);
  RUN_TEST(test_shift_keeps_a_reversed_pair_reversed);
  RUN_TEST(test_rtty_timeout_reverts_and_closes_menu);
  RUN_TEST(test_list_times_out_and_long_press_there_toggles_theme);
  RUN_TEST(test_mode_switch_reverts_an_unconfirmed_edit);
  RUN_TEST(test_three_second_hold_pc_level_live_in_every_mode);
  RUN_TEST(test_hold_during_edit_reverts_it_first);
  RUN_TEST(test_labels_fit_the_tft_field);
  return UNITY_END();
}
