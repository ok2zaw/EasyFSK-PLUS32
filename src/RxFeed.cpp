#include "RxFeed.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstring>

namespace RxFeed {

namespace {

constexpr uint32_t TEXT_RING = 1024; // power of two

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
Spectrum s_spectrum;
uint32_t s_spectrumSeq = 0;
char s_text[TEXT_RING];
uint32_t s_textWritten = 0;

} // namespace

void publishSpectrum(const Spectrum &frame) {
  portENTER_CRITICAL(&s_mux);
  s_spectrum = frame;
  s_spectrum.seq = ++s_spectrumSeq;
  portEXIT_CRITICAL(&s_mux);
}

bool latestSpectrum(Spectrum &out, uint32_t lastSeq) {
  bool fresh = false;
  portENTER_CRITICAL(&s_mux);
  if (s_spectrumSeq != 0 && s_spectrum.seq != lastSeq) {
    out = s_spectrum;
    fresh = true;
  }
  portEXIT_CRITICAL(&s_mux);
  return fresh;
}

void appendRxText(char c) {
  portENTER_CRITICAL(&s_mux);
  s_text[s_textWritten & (TEXT_RING - 1)] = c;
  s_textWritten++;
  portEXIT_CRITICAL(&s_mux);
}

size_t readRxText(uint32_t &cursor, char *out, size_t max) {
  size_t n = 0;
  portENTER_CRITICAL(&s_mux);
  if (s_textWritten - cursor > TEXT_RING) cursor = s_textWritten - TEXT_RING;
  while (cursor != s_textWritten && n < max) {
    out[n++] = s_text[cursor & (TEXT_RING - 1)];
    cursor++;
  }
  portEXIT_CRITICAL(&s_mux);
  return n;
}

} // namespace RxFeed
