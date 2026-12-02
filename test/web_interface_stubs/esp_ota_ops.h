#pragma once
// Host stub: the running OTA slot reported by /api/system.
struct esp_partition_t {
  const char *label;
};
inline const esp_partition_t *esp_ota_get_running_partition() {
  static const esp_partition_t app0 = {"app0"};
  return &app0;
}
