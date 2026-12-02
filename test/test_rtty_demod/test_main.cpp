#include <unity.h>

#include "Arduino.h"
#include "Baudot.h"
#include "RttyDemod.h"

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
  float baud = 45.45f;
  float markHz = 2125.0f;
  float spaceHz = 2295.0f;
  float offsetHz = 0.0f;     // transmitter mistuning
  float amplitude = 600.0f;  // ADC counts
  float noise = 0.0f;        // uniform noise peak, ADC counts
  float leadSeconds = 0.5f;  // idle mark before the first character
};

uint32_t s_rng = 0x12345678;
float noiseSample() {
  s_rng = s_rng * 1664525u + 1013904223u;
  return static_cast<float>(s_rng >> 8) / 8388608.0f - 1.0f;
}

// Baudot codes exactly as the transmitter produces them (shifts included).
std::vector<uint8_t> encode(const char *text) {
  Baudot::SendBuffer buffer;
  buffer.reset();
  for (const char *p = text; *p; ++p) buffer.addByte(static_cast<uint8_t>(*p));
  buffer.endWhenBufferEmpty = true;
  std::vector<uint8_t> codes;
  for (int guard = 0; guard < 1000; ++guard) {
    const Baudot::QueuedSymbol sym = buffer.nextSymbol();
    if (sym.baudotCode == Baudot::TX_END_FLAG) break;
    codes.push_back(sym.baudotCode);
  }
  return codes;
}

// Phase-continuous AFSK as raw 12-bit-style ADC samples (DC 2048):
// start bit space, 5 data bits LSB first (1 = mark), 1.5 stop bits mark.
std::vector<float> synthesize(const std::vector<uint8_t> &codes, const Signal &sig) {
  std::vector<float> out;
  float phase = 0;
  float clock = 0; // fractional sample accounting
  const float spb = kFs / sig.baud;
  auto emit = [&](bool mark, float bits) {
    clock += bits * spb;
    const int n = static_cast<int>(clock);
    clock -= n;
    const float hz = (mark ? sig.markHz : sig.spaceHz) + sig.offsetHz;
    for (int i = 0; i < n; ++i) {
      out.push_back(2048.0f + sig.amplitude * sinf(phase) + sig.noise * noiseSample());
      phase += 2.0f * kPi * hz / kFs;
      if (phase > 2.0f * kPi) phase -= 2.0f * kPi;
    }
  };
  emit(true, sig.leadSeconds * sig.baud);
  for (uint8_t code : codes) {
    emit(false, 1);
    for (int b = 0; b < 5; ++b) emit((code >> b) & 1, 1);
    emit(true, 1.5f);
  }
  emit(true, 10);
  return out;
}

std::string decode(const std::vector<float> &audio, const Signal &sig, RttyDemod &demod) {
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.baud, sig.markHz, sig.spaceHz));
  std::string text;
  char c;
  for (float s : audio) {
    if (demod.process(s, c)) text += c;
  }
  return text;
}

std::string roundTrip(const char *message, const Signal &sig) {
  RttyDemod demod;
  return decode(synthesize(encode(message), sig), sig, demod);
}

} // namespace

void test_decodes_clean_45_baud_letters_and_figures() {
  Signal sig;
  TEST_ASSERT_EQUAL_STRING("RYRYRY CQ CQ DE OK2ZAW OK2ZAW PSE K",
                           roundTrip("RYRYRY CQ CQ DE OK2ZAW OK2ZAW PSE K", sig).c_str());
}

void test_decodes_figures_with_unshift_on_space() {
  Signal sig;
  TEST_ASSERT_EQUAL_STRING("UR 599 001 73 TU", roundTrip("UR 599 001 73 TU", sig).c_str());
}

void test_decodes_line_breaks() {
  Signal sig;
  TEST_ASSERT_EQUAL_STRING("CQ\r\nTEST", roundTrip("CQ\r\nTEST", sig).c_str());
}

void test_decodes_50_and_75_baud() {
  Signal sig;
  sig.baud = 50.0f;
  TEST_ASSERT_EQUAL_STRING("CQ DE OK2ZAW", roundTrip("CQ DE OK2ZAW", sig).c_str());
  sig.baud = 75.0f;
  TEST_ASSERT_EQUAL_STRING("CQ DE OK2ZAW", roundTrip("CQ DE OK2ZAW", sig).c_str());
}

void test_decodes_with_noise() {
  Signal sig;
  sig.noise = 600.0f; // uniform noise as strong as the signal peak, full 5 kHz band
  TEST_ASSERT_EQUAL_STRING("RYRYRY CQ TEST DE OK2ZAW 599",
                           roundTrip("RYRYRY CQ TEST DE OK2ZAW 599", sig).c_str());
}

void test_tolerates_moderate_mistuning() {
  Signal sig;
  sig.offsetHz = 15.0f;
  TEST_ASSERT_EQUAL_STRING("CQ CQ DE OK2ZAW", roundTrip("CQ CQ DE OK2ZAW", sig).c_str());
  sig.offsetHz = -15.0f;
  TEST_ASSERT_EQUAL_STRING("CQ CQ DE OK2ZAW", roundTrip("CQ CQ DE OK2ZAW", sig).c_str());
}

void test_noise_only_produces_no_text_and_keeps_squelch_closed() {
  Signal sig;
  sig.amplitude = 0.0f;
  sig.noise = 800.0f;
  RttyDemod demod;
  const std::string text = decode(synthesize(encode("RYRYRYRYRYRY"), sig), sig, demod);
  TEST_ASSERT_EQUAL_STRING("", text.c_str());
  TEST_ASSERT_FALSE(demod.signalPresent());
}

void test_squelch_opens_on_signal() {
  Signal sig;
  RttyDemod demod;
  decode(synthesize(encode("RYRY"), sig), sig, demod);
  TEST_ASSERT_TRUE(demod.signalPresent());
  TEST_ASSERT_TRUE(demod.quality() > 10.0f);
}

void test_reverse_decodes_swapped_tones_only_when_enabled() {
  Signal sig;
  sig.markHz = 2295.0f; // transmitter with mark/space swapped
  sig.spaceHz = 2125.0f;
  const std::vector<float> audio = synthesize(encode("CQ DE OK2ZAW"), sig);
  RttyDemod demod;
  std::string text;
  char c;
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.baud, 2125.0f, 2295.0f, true));
  for (float s : audio)
    if (demod.process(s, c)) text += c;
  TEST_ASSERT_EQUAL_STRING("CQ DE OK2ZAW", text.c_str());

  text.clear();
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.baud, 2125.0f, 2295.0f, false));
  for (float s : audio)
    if (demod.process(s, c)) text += c;
  TEST_ASSERT_TRUE(text != "CQ DE OK2ZAW");
}

void test_retune_follows_offset_signal_without_reset() {
  Signal sig;
  sig.offsetHz = 60.0f; // far outside the matched filters' tolerance
  const std::vector<float> audio = synthesize(encode("CQ CQ DE OK2ZAW OK2ZAW K"), sig);

  RttyDemod plain;
  const std::string untuned = decode(audio, sig, plain);
  TEST_ASSERT_TRUE(untuned.find("OK2ZAW") == std::string::npos);

  // Retune during the idle lead-in, as AFC does once the error is known.
  RttyDemod demod;
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.baud, sig.markHz, sig.spaceHz));
  std::string text;
  char c;
  for (size_t i = 0; i < audio.size(); ++i) {
    if (i == 2000) TEST_ASSERT_TRUE(demod.retune(sig.markHz + 60, sig.spaceHz + 60));
    if (demod.process(audio[i], c)) text += c;
  }
  TEST_ASSERT_EQUAL_STRING("CQ CQ DE OK2ZAW OK2ZAW K", text.c_str());
}

void test_small_retunes_mid_message_do_not_break_decoding() {
  Signal sig;
  sig.offsetHz = 20.0f;
  const std::vector<float> audio = synthesize(encode("RYRYRY THE QUICK BROWN FOX 0123456789"), sig);
  RttyDemod demod;
  TEST_ASSERT_TRUE(demod.configure(kFs, sig.baud, sig.markHz, sig.spaceHz));
  std::string text;
  char c;
  // AFC-like: walk the tones 2 Hz at a time towards the signal.
  float applied = 0;
  for (size_t i = 0; i < audio.size(); ++i) {
    if (i % 1000 == 0 && applied < 20.0f) {
      applied += 2.0f;
      TEST_ASSERT_TRUE(demod.retune(sig.markHz + applied, sig.spaceHz + applied));
    }
    if (demod.process(audio[i], c)) text += c;
  }
  TEST_ASSERT_EQUAL_STRING("RYRYRY THE QUICK BROWN FOX 0123456789", text.c_str());
}

void test_retune_rejects_a_different_shift_or_unconfigured() {
  RttyDemod demod;
  TEST_ASSERT_FALSE(demod.retune(2125, 2295));
  TEST_ASSERT_TRUE(demod.configure(kFs, 45.45f, 2125, 2295));
  TEST_ASSERT_FALSE(demod.retune(2125, 2550));
  TEST_ASSERT_TRUE(demod.retune(2100, 2270));
}

void test_rejects_unusable_configuration() {
  RttyDemod demod;
  TEST_ASSERT_FALSE(demod.configure(kFs, 10.0f, 2125, 2295)); // bit longer than the filter
  TEST_ASSERT_FALSE(demod.configure(kFs, 45.45f, 2125, 2125));
  TEST_ASSERT_FALSE(demod.configure(kFs, 45.45f, 4900, 4800)); // reference above Nyquist
  char c;
  TEST_ASSERT_FALSE(demod.process(1.0f, c));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_decodes_clean_45_baud_letters_and_figures);
  RUN_TEST(test_decodes_figures_with_unshift_on_space);
  RUN_TEST(test_decodes_line_breaks);
  RUN_TEST(test_decodes_50_and_75_baud);
  RUN_TEST(test_decodes_with_noise);
  RUN_TEST(test_tolerates_moderate_mistuning);
  RUN_TEST(test_noise_only_produces_no_text_and_keeps_squelch_closed);
  RUN_TEST(test_squelch_opens_on_signal);
  RUN_TEST(test_reverse_decodes_swapped_tones_only_when_enabled);
  RUN_TEST(test_retune_follows_offset_signal_without_reset);
  RUN_TEST(test_small_retunes_mid_message_do_not_break_decoding);
  RUN_TEST(test_retune_rejects_a_different_shift_or_unconfigured);
  RUN_TEST(test_rejects_unusable_configuration);
  return UNITY_END();
}
