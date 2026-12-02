#include <unity.h>

#include "Arduino.h"
#include "EncoderControl.h"

SerialMock Serial; // linked in by the other sources of this env

void setUp() {}
void tearDown() {}

namespace {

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

} // namespace

void test_cw_rotation_sets_speed_within_limits() {
  EncoderControl c;
  auto out = c.handle(0, turn(1), true, 20, 700, 50);
  TEST_ASSERT_TRUE(out.setSpeed);
  TEST_ASSERT_EQUAL_UINT8(21, out.speedWpm);
  TEST_ASSERT_FALSE(out.setPitch);
  TEST_ASSERT_EQUAL(EncoderControl::Target::Speed, c.target());

  out = c.handle(10, turn(-3), true, 7, 700, 50);
  TEST_ASSERT_EQUAL_UINT8(5, out.speedWpm); // clamped at 5
  out = c.handle(20, turn(-1), true, 5, 700, 50);
  TEST_ASSERT_FALSE(out.setSpeed);          // already at the limit
  out = c.handle(30, turn(2), true, 98, 700, 50);
  TEST_ASSERT_EQUAL_UINT8(99, out.speedWpm);
}

void test_short_press_toggles_pitch_editing() {
  EncoderControl c;
  c.handle(0, click(), true, 20, 700, 50);
  TEST_ASSERT_EQUAL(EncoderControl::Target::Pitch, c.target());
  auto out = c.handle(10, turn(2), true, 20, 700, 50);
  TEST_ASSERT_TRUE(out.setPitch);
  TEST_ASSERT_EQUAL_UINT16(720, out.pitchHz);
  TEST_ASSERT_FALSE(out.setSpeed);

  out = c.handle(20, turn(-1), true, 20, 703, 50); // odd stored pitch snaps to the grid
  TEST_ASSERT_EQUAL_UINT16(690, out.pitchHz);
  out = c.handle(30, turn(-100), true, 20, 700, 50);
  TEST_ASSERT_EQUAL_UINT16(300, out.pitchHz);

  c.handle(40, click(), true, 20, 700, 50);
  TEST_ASSERT_EQUAL(EncoderControl::Target::Speed, c.target());
}

void test_pitch_editing_times_out_to_speed() {
  EncoderControl c;
  c.handle(0, click(), true, 20, 700, 50);
  c.handle(5000, turn(1), true, 20, 700, 50);  // use restarts the timeout
  c.handle(14000, {}, true, 20, 710, 50);
  TEST_ASSERT_EQUAL(EncoderControl::Target::Pitch, c.target());
  c.handle(15001, {}, true, 20, 710, 50);
  TEST_ASSERT_EQUAL(EncoderControl::Target::Speed, c.target());
}

void test_rtty_rotation_and_click_do_nothing() {
  EncoderControl c;
  auto out = c.handle(0, turn(3), false, 20, 700, 50);
  TEST_ASSERT_FALSE(out.setSpeed);
  TEST_ASSERT_FALSE(out.setPitch);
  out = c.handle(10, click(), false, 20, 700, 50);
  TEST_ASSERT_EQUAL(EncoderControl::Target::None, c.target());
}

void test_long_press_toggles_theme_in_every_mode() {
  EncoderControl c;
  TEST_ASSERT_TRUE(c.handle(0, longPress(), true, 20, 700, 50).toggleTheme);
  TEST_ASSERT_TRUE(c.handle(10, longPress(), false, 20, 700, 50).toggleTheme);
  TEST_ASSERT_FALSE(c.handle(20, click(), true, 20, 700, 50).toggleTheme);
}

void test_switching_to_rtty_and_back_starts_at_speed() {
  EncoderControl c;
  c.handle(0, click(), true, 20, 700, 50);
  c.handle(10, {}, false, 20, 700, 50);
  c.handle(20, {}, true, 20, 700, 50);
  TEST_ASSERT_EQUAL(EncoderControl::Target::Speed, c.target());
}

void test_three_second_hold_selects_pc_level_in_every_mode() {
  for (bool cw : {true, false}) {
    EncoderControl c;
    auto out = c.handle(0, hold3s(), cw, 20, 700, 50);
    TEST_ASSERT_FALSE(out.toggleTheme);
    TEST_ASSERT_EQUAL(EncoderControl::Target::PcLevel, c.target());
    out = c.handle(10, turn(3), cw, 20, 700, 50);
    TEST_ASSERT_TRUE(out.setPcLevel);
    TEST_ASSERT_EQUAL_UINT8(56, out.pcLevelPct);
    TEST_ASSERT_FALSE(out.setSpeed);
    TEST_ASSERT_FALSE(out.setPitch);
    out = c.handle(20, turn(-60), cw, 20, 700, 56);
    TEST_ASSERT_EQUAL_UINT8(0, out.pcLevelPct);
    // short press returns to the mode's own target, without side effects
    out = c.handle(30, click(), cw, 20, 700, 0);
    TEST_ASSERT_EQUAL(cw ? EncoderControl::Target::Speed : EncoderControl::Target::None, c.target());
  }
}

void test_pc_level_times_out_and_clamps_high() {
  EncoderControl c;
  c.handle(0, hold3s(), true, 20, 700, 98);
  auto out = c.handle(100, turn(5), true, 20, 700, 98);
  TEST_ASSERT_EQUAL_UINT8(100, out.pcLevelPct);
  c.handle(10099, {}, true, 20, 700, 100);
  TEST_ASSERT_EQUAL(EncoderControl::Target::PcLevel, c.target());
  c.handle(10101, {}, true, 20, 700, 100);
  TEST_ASSERT_EQUAL(EncoderControl::Target::Speed, c.target());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_cw_rotation_sets_speed_within_limits);
  RUN_TEST(test_short_press_toggles_pitch_editing);
  RUN_TEST(test_pitch_editing_times_out_to_speed);
  RUN_TEST(test_rtty_rotation_and_click_do_nothing);
  RUN_TEST(test_long_press_toggles_theme_in_every_mode);
  RUN_TEST(test_switching_to_rtty_and_back_starts_at_speed);
  RUN_TEST(test_three_second_hold_selects_pc_level_in_every_mode);
  RUN_TEST(test_pc_level_times_out_and_clamps_high);
  return UNITY_END();
}
