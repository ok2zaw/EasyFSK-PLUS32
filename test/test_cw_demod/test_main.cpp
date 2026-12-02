#include <unity.h>

#include "Arduino.h"
#include "CwDemod.h"
#include "Morse.h"

#include <math.h>
#include <string>
#include <vector>

SerialMock Serial;

void setUp() { Serial.reset(); }
void tearDown() {}

namespace {

constexpr float kFs = 10000.0f; // AdcMonitor audio tap rate
constexpr float kPi = 3.14159265358979323846f;

struct Signal {
  float wpm = 20.0f;
  float pitchHz = 700.0f;
  float offsetHz = 0.0f;
  float amplitude = 600.0f; // ADC counts
  float noise = 0.0f;       // uniform noise peak, ADC counts
  float leadMs = 500.0f;
};

uint32_t s_rng = 0x2468ACE1;
float noiseSample() {
  s_rng = s_rng * 1664525u + 1013904223u;
  return static_cast<float>(s_rng >> 8) / 8388608.0f - 1.0f;
}

// Keyed sine with 5 ms raised-cosine edges, standard 1/3/7 dit spacing.
std::vector<float> synthesize(const char *text, const Signal &sig) {
  std::vector<bool> key; // one entry per sample
  const float ditSamples = 1.2f / sig.wpm * kFs;
  auto push = [&](bool down, float dits) {
    const int n = static_cast<int>(dits * ditSamples + 0.5f);
    key.insert(key.end(), n, down);
  };
  push(false, sig.leadMs / 1000.0f * kFs / ditSamples);
  for (const char *p = text; *p; ++p) {
    if (*p == ' ') {
      push(false, 4); // 3 already sent after the previous character
      continue;
    }
    const char *pattern = Morse::lookupPattern(static_cast<uint8_t>(*p));
    if (pattern == nullptr) continue;
    for (const char *e = pattern; *e; ++e) {
      push(true, *e == '.' ? 1 : 3);
      push(false, 1);
    }
    push(false, 2);
  }
  push(false, 12);

  std::vector<float> out;
  out.reserve(key.size());
  const int ramp = static_cast<int>(0.005f * kFs);
  float gain = 0;
  float phase = 0;
  for (bool down : key) {
    gain += (down ? 1.0f : -1.0f) / ramp;
    gain = gain < 0 ? 0 : (gain > 1 ? 1 : gain);
    const float shaped = 0.5f - 0.5f * cosf(kPi * gain);
    out.push_back(2048.0f + sig.amplitude * shaped * sinf(phase) + sig.noise * noiseSample());
    phase += 2.0f * kPi * (sig.pitchHz + sig.offsetHz) / kFs;
    if (phase > 2.0f * kPi) phase -= 2.0f * kPi;
  }
  return out;
}

std::string decode(const std::vector<float> &audio, CwDemod &demod) {
  std::string text;
  char c;
  for (float s : audio) {
    if (demod.process(s, c)) text += c;
  }
  while (!text.empty() && text.back() == ' ') text.pop_back();
  return text;
}

std::string roundTrip(const char *message, const Signal &sig, float initialWpm) {
  CwDemod demod;
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.pitchHz, initialWpm));
  return decode(synthesize(message, sig), demod);
}

bool endsWith(const std::string &s, const std::string &suffix) {
  return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

void test_decodes_clean_20_wpm() {
  Signal sig;
  TEST_ASSERT_EQUAL_STRING("CQ CQ DE OK2ZAW OK2ZAW K", roundTrip("CQ CQ DE OK2ZAW OK2ZAW K", sig, 20).c_str());
}

void test_decodes_digits_and_punctuation() {
  Signal sig;
  TEST_ASSERT_EQUAL_STRING("UR 599 5NN 73 TU / ?", roundTrip("UR 599 5NN 73 TU / ?", sig, 20).c_str());
}

void test_tracks_faster_and_slower_senders() {
  Signal fast;
  fast.wpm = 32.0f;
  std::string text = roundTrip("VVV VVV CQ DE OK2ZAW K", fast, 18);
  TEST_ASSERT_TRUE_MESSAGE(endsWith(text, "CQ DE OK2ZAW K"), text.c_str());

  Signal slow;
  slow.wpm = 12.0f;
  text = roundTrip("VVV VVV CQ DE OK2ZAW K", slow, 25);
  TEST_ASSERT_TRUE_MESSAGE(endsWith(text, "CQ DE OK2ZAW K"), text.c_str());
}

void test_speed_estimate_follows_sender() {
  Signal sig;
  sig.wpm = 28.0f;
  CwDemod demod;
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.pitchHz, 15));
  decode(synthesize("PARIS PARIS PARIS PARIS", sig), demod);
  TEST_ASSERT_FLOAT_WITHIN(3.0f, 28.0f, demod.wpm());
}

void test_decodes_with_noise() {
  Signal sig;
  sig.noise = 600.0f; // uniform noise as strong as the tone peak, full 5 kHz band
  TEST_ASSERT_EQUAL_STRING("CQ TEST DE OK2ZAW 599", roundTrip("CQ TEST DE OK2ZAW 599", sig, 20).c_str());
}

void test_locks_onto_much_faster_sender_within_two_characters() {
  Signal sig;
  sig.wpm = 35.0f;
  const std::string text = roundTrip("CQ CQ TEST DE OK2ZAW 599", sig, 20);
  TEST_ASSERT_TRUE_MESSAGE(endsWith(text, "Q TEST DE OK2ZAW 599"), text.c_str());
}

void test_tolerates_mistuning() {
  Signal sig;
  sig.offsetHz = 30.0f;
  TEST_ASSERT_EQUAL_STRING("CQ DE OK2ZAW", roundTrip("CQ DE OK2ZAW", sig, 20).c_str());
  sig.offsetHz = -30.0f;
  TEST_ASSERT_EQUAL_STRING("CQ DE OK2ZAW", roundTrip("CQ DE OK2ZAW", sig, 20).c_str());
}

void test_retune_follows_far_mistuned_signal() {
  Signal sig;
  sig.offsetHz = 90.0f; // outside the 8 ms window's usable +/-60 Hz
  const std::vector<float> audio = synthesize("CQ DE OK2ZAW K", sig);
  CwDemod demod;
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.pitchHz, 20));
  std::string text;
  char c;
  for (size_t i = 0; i < audio.size(); ++i) {
    if (i == 1000) TEST_ASSERT_TRUE(demod.retune(sig.pitchHz + 90));
    if (demod.process(audio[i], c)) text += c;
  }
  while (!text.empty() && text.back() == ' ') text.pop_back();
  TEST_ASSERT_EQUAL_STRING("CQ DE OK2ZAW K", text.c_str());

  CwDemod off;
  TEST_ASSERT_FALSE(off.retune(700)); // not configured
}

void test_noise_only_produces_no_text() {
  Signal sig;
  sig.amplitude = 0.0f;
  sig.noise = 800.0f;
  sig.leadMs = 30000.0f;
  CwDemod demod;
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.pitchHz, 20));
  const std::string text = decode(synthesize("", sig), demod);
  TEST_ASSERT_EQUAL_STRING("", text.c_str());
  TEST_ASSERT_FALSE(demod.signalPresent());
}

void test_rejects_unusable_configuration() {
  CwDemod demod;
  TEST_ASSERT_FALSE(demod.configure(kFs, 6000, 20)); // above Nyquist
  TEST_ASSERT_FALSE(demod.configure(kFs, 700, 0));
  TEST_ASSERT_FALSE(demod.configure(100, 30, 20)); // window too short
  char c;
  TEST_ASSERT_FALSE(demod.process(1.0f, c));
}

void test_morse_reverse_lookup_matches_table() {
  TEST_ASSERT_EQUAL_CHAR('A', Morse::decodePattern(".-"));
  TEST_ASSERT_EQUAL_CHAR('0', Morse::decodePattern("-----"));
  TEST_ASSERT_EQUAL_CHAR('?', Morse::decodePattern("..--.."));
  TEST_ASSERT_EQUAL_CHAR(0, Morse::decodePattern("........"));
  TEST_ASSERT_EQUAL_CHAR(0, Morse::decodePattern(""));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_decodes_clean_20_wpm);
  RUN_TEST(test_decodes_digits_and_punctuation);
  RUN_TEST(test_tracks_faster_and_slower_senders);
  RUN_TEST(test_speed_estimate_follows_sender);
  RUN_TEST(test_decodes_with_noise);
  RUN_TEST(test_locks_onto_much_faster_sender_within_two_characters);
  RUN_TEST(test_tolerates_mistuning);
  RUN_TEST(test_retune_follows_far_mistuned_signal);
  RUN_TEST(test_noise_only_produces_no_text);
  RUN_TEST(test_rejects_unusable_configuration);
  RUN_TEST(test_morse_reverse_lookup_matches_table);
  return UNITY_END();
}
