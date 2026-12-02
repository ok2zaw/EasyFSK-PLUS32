#pragma once
// Host stub for /api/system's reset reason.
typedef int esp_reset_reason_t;
inline esp_reset_reason_t esp_reset_reason() { return 1; } // ESP_RST_POWERON
