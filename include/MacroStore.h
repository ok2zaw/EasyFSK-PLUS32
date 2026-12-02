#pragma once

class AsyncWebServer;

// Transmit macros in /macros.json (see Macros.h):
//   GET  /api/macros        -> {"ok":true,"macros":[...]} (defaults if none saved)
//   POST /api/macros        {"macros":[...]} -> saved set, or 400 with errors
//   POST /api/macros/reset  -> back to the defaults
namespace MacroStore {

void registerRoutes(AsyncWebServer &server);

} // namespace MacroStore
