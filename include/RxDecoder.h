#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// RTTY receive decoder task. Reads every sample of AdcMonitor's 10 kHz
// GPIO34 tap (the same DMA stream as the level meter and the TFT spectrum;
// no second sampler), runs RttyDemod and passes decoded characters to the
// TFT RX text line.
//
// Active while the configuration's rxMonitorMode is RTTY. Baud rate, the
// Mark/Space tones (tci.markHz/spaceHz) and rxReverse follow the configuration; changes
// apply within about a second. Characters are not shown while this unit is
// transmitting (the receiver audio would only echo our own TX).
// Core 0, priority 11: above AsyncTCP (10) so web traffic cannot make it
// fall behind the 410 ms sample ring; it sleeps 20 ms between short bursts.
// ---------------------------------------------------------------------------

namespace RxDecoder {

void begin();

bool active();         // RTTY monitor mode with a usable configuration
bool signalPresent();  // squelch open
float quality();       // tone/reference power ratio (1 = noise)
uint32_t decodedChars();
uint32_t framingErrors();

} // namespace RxDecoder
