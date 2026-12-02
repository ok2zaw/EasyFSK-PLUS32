#include <unity.h>

#include "Arduino.h"
#include "EncoderDecoder.h"

SerialMock Serial; // linked in by the other sources of this env

void setUp() {}
void tearDown() {}

namespace {

// One detent clockwise from the resting position A=B=1: 11 -> 10 -> 00 -> 01 -> 11.
const uint8_t kCw[] = {2, 0, 1, 3};
const uint8_t kCcw[] = {1, 0, 2, 3};

struct Bench {
  EncoderDecoder dec;
  uint32_t now = 0;
  uint8_t ab = 3;
  bool button = false;
  int steps = 0;
  int clicks = 0;
  int longs = 0;
  int holds = 0;

  void tick(uint32_t ms = 3) {
    now += ms;
    const auto ev = dec.update(now, ab & 2, ab & 1, button);
    steps += ev.steps;
    clicks += ev.click;
    longs += ev.longPress;
    holds += ev.hold;
  }
  void turn(const uint8_t *seq) {
    for (int i = 0; i < 4; ++i) {
      ab = seq[i];
      tick();
    }
  }
  void hold(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 3) tick();
  }
};

} // namespace

void test_counts_one_step_per_detent_both_directions() {
  Bench b;
  b.tick();
  for (int i = 0; i < 5; ++i) b.turn(kCw);
  TEST_ASSERT_EQUAL(5, b.steps);
  for (int i = 0; i < 7; ++i) b.turn(kCcw);
  TEST_ASSERT_EQUAL(-2, b.steps);
}

void test_contact_bounce_does_not_step() {
  Bench b;
  b.tick();
  for (int i = 0; i < 10; ++i) { // 11 <-> 10 chatter at the detent
    b.ab = 2; b.tick(1);
    b.ab = 3; b.tick(1);
  }
  TEST_ASSERT_EQUAL(0, b.steps);
}

void test_missed_sample_costs_at_most_one_step() {
  Bench b;
  b.tick();
  // 11 -> 10 -> (00 missed) -> 01 -> 11: the jump 10 -> 01 is invalid.
  b.ab = 2; b.tick();
  b.ab = 1; b.tick();
  b.ab = 3; b.tick();
  TEST_ASSERT_TRUE(b.steps == 0 || b.steps == 1);
  const int before = b.steps;
  for (int i = 0; i < 3; ++i) b.turn(kCw);
  TEST_ASSERT_EQUAL(before + 3, b.steps);
}

void test_short_press_is_a_click_after_release() {
  Bench b;
  b.tick();
  b.button = true;
  b.hold(200);
  TEST_ASSERT_EQUAL(0, b.clicks);
  b.button = false;
  b.hold(50);
  TEST_ASSERT_EQUAL(1, b.clicks);
  TEST_ASSERT_EQUAL(0, b.longs);
}

void test_release_after_one_to_three_seconds_is_a_long_press() {
  Bench b;
  b.tick();
  b.button = true;
  b.hold(1500);
  TEST_ASSERT_EQUAL(0, b.longs); // decided on release
  b.button = false;
  b.hold(50);
  TEST_ASSERT_EQUAL(1, b.longs);
  TEST_ASSERT_EQUAL(0, b.clicks);
  TEST_ASSERT_EQUAL(0, b.holds);
}

void test_three_second_hold_fires_once_while_held_and_nothing_on_release() {
  Bench b;
  b.tick();
  b.button = true;
  b.hold(2950);
  TEST_ASSERT_EQUAL(0, b.holds);
  b.hold(100);
  TEST_ASSERT_EQUAL(1, b.holds);
  b.hold(3000);
  TEST_ASSERT_EQUAL(1, b.holds);
  b.button = false;
  b.hold(50);
  TEST_ASSERT_EQUAL(0, b.clicks);
  TEST_ASSERT_EQUAL(0, b.longs);
}

void test_button_bounce_and_glitches_are_ignored() {
  Bench b;
  b.tick();
  for (int i = 0; i < 5; ++i) { // 5 ms glitches
    b.button = true; b.hold(6);
    b.button = false; b.hold(6);
  }
  TEST_ASSERT_EQUAL(0, b.clicks);
  TEST_ASSERT_EQUAL(0, b.longs);
}

void test_button_held_at_start_is_not_a_press() {
  Bench b;
  b.button = true;
  b.tick();
  b.hold(4000);
  b.button = false;
  b.hold(50);
  TEST_ASSERT_EQUAL(0, b.longs);
  TEST_ASSERT_EQUAL(0, b.holds);
  TEST_ASSERT_EQUAL(0, b.clicks);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_counts_one_step_per_detent_both_directions);
  RUN_TEST(test_contact_bounce_does_not_step);
  RUN_TEST(test_missed_sample_costs_at_most_one_step);
  RUN_TEST(test_short_press_is_a_click_after_release);
  RUN_TEST(test_release_after_one_to_three_seconds_is_a_long_press);
  RUN_TEST(test_three_second_hold_fires_once_while_held_and_nothing_on_release);
  RUN_TEST(test_button_bounce_and_glitches_are_ignored);
  RUN_TEST(test_button_held_at_start_is_not_a_press);
  return UNITY_END();
}
