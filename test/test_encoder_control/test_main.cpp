#include <unity.h>

#include "Arduino.h"
#include "EncoderControl.h"

#include <string.h>

SerialMock Serial; // linked in by the other sources of this env

void setUp() {}
void tearDown() {}

namespace {

using T = EncoderControl::Target;
using V = EncoderControl::Values;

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
V rttyValues() { return V(); }

// Feeds an event and keeps the values, as Encoder.cpp does.
struct Knob {
  EncoderControl c;
  V v;
  uint32_t now = 0;
  EncoderControl::Output last;
  explicit Knob(const V &start) : v(start) {}
  EncoderControl::Output send(const EncoderDecoder::Events &ev, uint32_t dt = 10) {
    now += dt;
    last = c.handle(now, ev, v);
    v = last.values;
    return last;
  }
};

} // namespace

// ---- CW ----

void test_cw_rotation_sets_speed_within_limits() {
  Knob k(cwValues());
  auto out = k.send(turn(1));
  TEST_ASSERT_EQUAL_UINT8(21, k.v.speedWpm);
  TEST_ASSERT_EQUAL_UINT8(EncoderControl::kSpeed, out.changed);
  TEST_ASSERT_EQUAL(T::Speed, k.c.target());
  k.send(turn(-100 / 2));
  k.send(turn(-50));
  TEST_ASSERT_EQUAL_UINT8(5, k.v.speedWpm);
  out = k.send(turn(-1));
  TEST_ASSERT_EQUAL_UINT8(0, out.changed); // at the limit
}

void test_cw_short_press_toggles_pitch_and_long_press_resets_it() {
  Knob k(cwValues());
  k.send(click());
  TEST_ASSERT_EQUAL(T::Pitch, k.c.target());
  k.send(turn(3));
  TEST_ASSERT_EQUAL_UINT16(730, k.v.pitchHz);
  auto out = k.send(longPress());
  TEST_ASSERT_FALSE(out.toggleTheme);
  TEST_ASSERT_EQUAL_UINT16(700, k.v.pitchHz);
  TEST_ASSERT_EQUAL_UINT8(EncoderControl::kPitch, out.changed);
  k.send(click());
  TEST_ASSERT_EQUAL(T::Speed, k.c.target());
}

void test_cw_long_press_on_speed_toggles_theme() {
  Knob k(cwValues());
  auto out = k.send(longPress());
  TEST_ASSERT_TRUE(out.toggleTheme);
  TEST_ASSERT_EQUAL_UINT8(0, out.changed);
}

void test_pitch_snaps_to_grid_and_times_out() {
  V v = cwValues();
  v.pitchHz = 703;
  Knob k(v);
  k.send(click());
  k.send(turn(-1));
  TEST_ASSERT_EQUAL_UINT16(690, k.v.pitchHz);
  k.send(kNone, 9999);
  TEST_ASSERT_EQUAL(T::Pitch, k.c.target());
  k.send(kNone, 2);
  TEST_ASSERT_EQUAL(T::Speed, k.c.target());
}

// ---- RTTY menu ----

void test_rtty_rotation_alone_changes_nothing() {
  Knob k(rttyValues());
  auto out = k.send(turn(5));
  TEST_ASSERT_EQUAL_UINT8(0, out.changed);
  TEST_ASSERT_EQUAL(T::None, k.c.target());
}

void test_rtty_menu_cycles_mark_shift_baud_rev_off() {
  Knob k(rttyValues());
  const T order[] = {T::Mark, T::Shift, T::Baud, T::Rev, T::None};
  for (T t : order) {
    k.send(click());
    TEST_ASSERT_EQUAL(t, k.c.target());
  }
}

void test_mark_moves_pair_keeping_shift_and_range() {
  Knob k(rttyValues());
  k.send(click()); // MARK
  auto out = k.send(turn(-3));
  TEST_ASSERT_EQUAL_UINT16(2095, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT16(2265, k.v.spaceHz);
  TEST_ASSERT_EQUAL_UINT8(EncoderControl::kTones, out.changed);
  k.send(turn(127));
  k.send(turn(127));
  TEST_ASSERT_EQUAL_UINT16(2830, k.v.markHz); // space at the 3000 Hz limit (clamped)
  TEST_ASSERT_EQUAL_UINT16(3000, k.v.spaceHz);
}

void test_shift_steps_through_standard_values() {
  Knob k(rttyValues());
  k.send(click());
  k.send(click()); // SHIFT
  k.send(turn(2));
  TEST_ASSERT_EQUAL_UINT16(2125, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT16(2550, k.v.spaceHz); // 425
  k.send(turn(10));
  TEST_ASSERT_EQUAL_UINT16(2975, k.v.spaceHz); // 850, the largest
  k.send(longPress());
  TEST_ASSERT_EQUAL_UINT16(2295, k.v.spaceHz); // back to 170
}

void test_shift_keeps_a_reversed_pair_reversed() {
  V v = rttyValues();
  v.markHz = 2295;
  v.spaceHz = 2125;
  Knob k(v);
  k.send(click());
  k.send(click());
  k.send(turn(1)); // 200
  TEST_ASSERT_EQUAL_UINT16(2295, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT16(2095, k.v.spaceHz);
}

void test_baud_and_rev_items_and_their_defaults() {
  Knob k(rttyValues());
  k.send(click());
  k.send(click());
  k.send(click()); // BAUD
  auto out = k.send(turn(1));
  TEST_ASSERT_EQUAL_UINT16(5000, k.v.baudX100);
  TEST_ASSERT_EQUAL_UINT8(EncoderControl::kBaud, out.changed);
  k.send(turn(5));
  TEST_ASSERT_EQUAL_UINT16(7500, k.v.baudX100);
  k.send(longPress());
  TEST_ASSERT_EQUAL_UINT16(4545, k.v.baudX100);

  k.send(click()); // REV
  out = k.send(turn(1));
  TEST_ASSERT_TRUE(k.v.rxReverse);
  TEST_ASSERT_EQUAL_UINT8(EncoderControl::kRev, out.changed);
  k.send(turn(2));
  TEST_ASSERT_TRUE(k.v.rxReverse); // even steps: no change
  out = k.send(longPress());
  TEST_ASSERT_FALSE(k.v.rxReverse);
  TEST_ASSERT_FALSE(out.toggleTheme);
}

void test_mark_long_press_restores_2125_with_same_shift() {
  V v = rttyValues();
  v.markHz = 1500;
  v.spaceHz = 1925; // shift 425
  Knob k(v);
  k.send(click());
  k.send(longPress());
  TEST_ASSERT_EQUAL_UINT16(2125, k.v.markHz);
  TEST_ASSERT_EQUAL_UINT16(2550, k.v.spaceHz);
}

void test_rtty_long_press_outside_menu_toggles_theme() {
  Knob k(rttyValues());
  TEST_ASSERT_TRUE(k.send(longPress()).toggleTheme);
}

void test_menu_times_out() {
  Knob k(rttyValues());
  k.send(click());
  k.send(click());
  k.send(kNone, 10001);
  TEST_ASSERT_EQUAL(T::None, k.c.target());
}

void test_switching_mode_drops_other_mode_targets() {
  Knob k(rttyValues());
  k.send(click()); // MARK
  k.v.cw = true;
  k.send(kNone);
  TEST_ASSERT_EQUAL(T::Speed, k.c.target());
  k.send(click()); // PITCH
  k.v.cw = false;
  k.send(kNone);
  TEST_ASSERT_EQUAL(T::None, k.c.target());
}

// ---- PC level (both modes) ----

void test_three_second_hold_selects_pc_level_in_every_mode() {
  for (bool cw : {true, false}) {
    Knob k(cw ? cwValues() : rttyValues());
    auto out = k.send(hold3s());
    TEST_ASSERT_FALSE(out.toggleTheme);
    TEST_ASSERT_EQUAL(T::PcLevel, k.c.target());
    out = k.send(turn(3));
    TEST_ASSERT_EQUAL_UINT8(56, k.v.pcLevelPct);
    TEST_ASSERT_EQUAL_UINT8(EncoderControl::kPcLevel, out.changed);
    k.send(turn(-60));
    TEST_ASSERT_EQUAL_UINT8(0, k.v.pcLevelPct);
    k.send(longPress());
    TEST_ASSERT_EQUAL_UINT8(50, k.v.pcLevelPct);
    k.send(click());
    TEST_ASSERT_EQUAL(cw ? T::Speed : T::None, k.c.target());
  }
}

void test_describe_labels() {
  V v = rttyValues();
  char text[20];
  EncoderControl::describe(T::Mark, v, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("MARK 2125 Hz", text);
  EncoderControl::describe(T::Shift, v, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("SHIFT 170 Hz", text);
  EncoderControl::describe(T::Baud, v, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("BAUD 45.45", text);
  EncoderControl::describe(T::Rev, v, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("REV OFF", text);
  EncoderControl::describe(T::PcLevel, v, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("PC AF 50%", text);
  EncoderControl::describe(T::Speed, v, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("", text);
  TEST_ASSERT_TRUE(strlen("PITCH 1200 Hz") <= 15); // fits the TFT field
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_cw_rotation_sets_speed_within_limits);
  RUN_TEST(test_cw_short_press_toggles_pitch_and_long_press_resets_it);
  RUN_TEST(test_cw_long_press_on_speed_toggles_theme);
  RUN_TEST(test_pitch_snaps_to_grid_and_times_out);
  RUN_TEST(test_rtty_rotation_alone_changes_nothing);
  RUN_TEST(test_rtty_menu_cycles_mark_shift_baud_rev_off);
  RUN_TEST(test_mark_moves_pair_keeping_shift_and_range);
  RUN_TEST(test_shift_steps_through_standard_values);
  RUN_TEST(test_shift_keeps_a_reversed_pair_reversed);
  RUN_TEST(test_baud_and_rev_items_and_their_defaults);
  RUN_TEST(test_mark_long_press_restores_2125_with_same_shift);
  RUN_TEST(test_rtty_long_press_outside_menu_toggles_theme);
  RUN_TEST(test_menu_times_out);
  RUN_TEST(test_switching_mode_drops_other_mode_targets);
  RUN_TEST(test_three_second_hold_selects_pc_level_in_every_mode);
  RUN_TEST(test_describe_labels);
  return UNITY_END();
}
