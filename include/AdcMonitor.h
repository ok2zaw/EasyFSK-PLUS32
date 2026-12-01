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

} // namespace AdcMonitor
