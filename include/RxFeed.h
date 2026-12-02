#pragma once

#include <stddef.h>
#include <stdint.h>

// ---------------------------------------------------------------------------
// Receive-side data shared with the web interface, so the web shows exactly
// what the TFT shows without a second FFT or decoder:
//   - spectrum frames: published by the display task after each FFT,
//   - decoded RX text: appended by the RxDecoder task.
// Producers and the web push task run on different tasks; every access is a
// short critical section. Readers keep their own sequence/cursor.
// ---------------------------------------------------------------------------

namespace RxFeed {

constexpr uint8_t SPECTRUM_BINS = 142; // same bins as the TFT spectrum

struct Spectrum {
  uint32_t seq = 0;          // set by publishSpectrum()
  uint16_t lowHz = 0;        // frequency of the left edge of bin 0
  uint16_t highHz = 0;       // right edge of the last bin
  uint16_t markHz = 0;       // tuning guide (CW: pitch)
  uint16_t spaceHz = 0;      // 0 in CW
  bool cw = false;
  bool decoderActive = false;
  bool signal = false;       // decoder squelch open
  float quality = 0;         // tone/reference power ratio (1 = noise)
  uint32_t framingErrors = 0;
  uint8_t rxWpm = 0;         // CW: decoder speed estimate, 0 otherwise
  bool tuneValid = false;
  int16_t tuneHz = 0;        // tuning error (signal minus configured tones)
  bool afc = false;          // AFC enabled
  int16_t afcHz = 0;         // AFC offset of the decoder
  uint8_t level[SPECTRUM_BINS] = {}; // 0..255 = -60..0 dBFS
};

void publishSpectrum(const Spectrum &frame);
// Copies the newest frame if its seq differs from `lastSeq`.
bool latestSpectrum(Spectrum &out, uint32_t lastSeq);

void appendRxText(char c);
// Copies characters after `cursor` (start with 0) and advances it. A reader
// that fell more than the ring size behind skips to the oldest kept text.
size_t readRxText(uint32_t &cursor, char *out, size_t max);

} // namespace RxFeed
