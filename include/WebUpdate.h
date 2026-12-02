#pragma once

class AsyncWebServer;

// ---------------------------------------------------------------------------
// Updates over the web interface, without the USB cable:
//   POST /api/update/firmware  multipart file = firmware.bin
//        Written to the inactive OTA slot (partitions.csv: app0/app1); the
//        boot slot switches only after the whole image verified, then the
//        ESP restarts. A failed or interrupted upload leaves the running
//        firmware untouched.
//   POST /api/update/web       multipart file = index.html (or another
//        web file from data/)
//        Replaces just that file in LittleFS (written to a temporary file,
//        then renamed), so /config.json is kept -- unlike `pio uploadfs`,
//        which rewrites the whole partition.
// Both refuse while transmitting, and only one upload runs at a time.
// Replies: {"ok":true} or {"ok":false,"message":"..."}.
// ---------------------------------------------------------------------------

namespace WebUpdate {

void registerRoutes(AsyncWebServer &server);

} // namespace WebUpdate
