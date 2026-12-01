#pragma once

#include "AdcLevel.h"

#include <stdint.h>

namespace AdcMonitor {

struct Snapshot : AdcLevel::Reading {
  uint32_t updatedAtMs = 0;
  // Total clipped windows since boot. `clipped` is cleared by each
  // getSnapshot() call (web level feed); independent readers such as the
  // TFT compare this counter instead.
  uint32_t clipEvents = 0;
};

// Starts DMA sampling of the RX audio input on GPIO34 and the worker task
// that publishes short-window peak-level and clipping measurements.
bool begin();
Snapshot getSnapshot();
// Same data without clearing `clipped` (for additional readers).
Snapshot getSnapshotPeek();

// Audio tap for the TFT spectrum/waterfall: the same DMA stream, decimated
// 2:1 (pair average) to AUDIO_TAP_RATE_HZ, kept in a lock-free ring.
constexpr uint32_t AUDIO_TAP_RATE_HZ = 10000;
// Copies the newest `count` raw 12-bit samples, oldest first. Returns false
// until enough samples exist or when no new data arrived for 500 ms.
bool copyRecentSamples(uint16_t *out, uint16_t count);

// Sequential reader for a consumer that needs every sample (RTTY decoder).
// `cursor` counts samples since boot; start with 0. Copies up to maxCount
// samples after `cursor` and advances it. A reader that fell more than
// ~300 ms behind is moved forward and `lost` (if given) adds the skip.
uint16_t readSamples(uint32_t &cursor, uint16_t *out, uint16_t maxCount, uint32_t *lost = nullptr);

} // namespace AdcMonitor
