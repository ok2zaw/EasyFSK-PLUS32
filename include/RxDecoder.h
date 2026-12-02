#pragma once

#include <stdint.h>

// ---------------------------------------------------------------------------
// RTTY receive decoder task. Reads every sample of AdcMonitor's 10 kHz
// GPIO34 tap (the same DMA stream as the level meter and the TFT spectrum;
// no second sampler), runs RttyDemod and passes decoded characters to the
// TFT RX text line.
//
// rxMonitorMode selects the RTTY decoder (RttyDemod: baud, tci.markHz/
// spaceHz, rxReverse) or the CW decoder (CwDemod: cwPitchHz, cwSpeedWpm as
// the initial speed guess). Changes apply within about a second. Characters are not shown while this unit is
// transmitting (the receiver audio would only echo our own TX).
// Core 0, priority 11: above AsyncTCP (10) so web traffic cannot make it
// fall behind the 410 ms sample ring; it sleeps 20 ms between short bursts.
// ---------------------------------------------------------------------------

namespace RxDecoder {

void begin();

bool active();         // decoder running with a usable configuration
bool cwMode();         // true: CW decoder, false: RTTY decoder
float wpm();           // CW: received speed estimate, 0 in RTTY
bool signalPresent();  // squelch open
float quality();       // RTTY: tone/reference power; CW: peak/floor (1 = noise)
uint32_t decodedChars();
uint32_t framingErrors();
bool afcEnabled();
float afcOffsetHz();   // AFC: decoder tones minus configured tones, Hz

} // namespace RxDecoder
