#include "AdcMonitor.h"

#include "Pins.h"

#include <Arduino.h>
#include <driver/adc.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstring>

namespace AdcMonitor {

namespace {

constexpr uint32_t kSampleRateHz = 20000;
constexpr uint32_t kReadBufferBytes = 512;
constexpr uint32_t kAdc1ChannelMask = 1U << ADC1_CHANNEL_6;
constexpr uint8_t kAudioChannel = ADC1_CHANNEL_6; // GPIO34

constexpr uint16_t kTapSize = 4096; // power of two; 410 ms at 10 kHz
uint16_t s_tap[kTapSize];
volatile uint32_t s_tapWritten = 0; // total decimated samples written
volatile uint32_t s_tapUpdatedMs = 0;

uint32_t s_overflowReads = 0;

portMUX_TYPE s_snapshotMux = portMUX_INITIALIZER_UNLOCKED;
Snapshot s_snapshot;

void publish(const AdcLevel::Reading &reading) {
  portENTER_CRITICAL(&s_snapshotMux);
  if (s_snapshot.valid) {
    s_snapshot.levelPct = static_cast<uint8_t>(
        (3U * s_snapshot.levelPct + reading.levelPct + 2U) / 4U);
  } else {
    s_snapshot.levelPct = reading.levelPct;
  }
  s_snapshot.clipped = s_snapshot.clipped || reading.clipped;
  if (reading.clipped) s_snapshot.clipEvents++;
  s_snapshot.valid = reading.valid;
  s_snapshot.updatedAtMs = millis();
  portEXIT_CRITICAL(&s_snapshotMux);
}

void samplingTask(void *) {
  uint8_t buffer[kReadBufferBytes];
  AdcLevel::WindowAnalyzer analyzer;
  uint16_t pairFirst = 0;
  bool havePairFirst = false;

  uint32_t lastOverflowLogMs = 0;
  for (;;) {
    uint32_t bytesRead = 0;
    esp_err_t result = adc_digi_read_bytes(buffer, sizeof(buffer), &bytesRead, 100);
    if (result == ESP_ERR_TIMEOUT) continue;
    if (result == ESP_ERR_INVALID_STATE) {
      // IDF 4.4: the driver's ring buffer overflowed at some point. The flag
      // is sticky, but this read still returned valid data -- use it.
      // (Discarding it stopped all audio for good after the first overflow.)
      s_overflowReads++;
      const uint32_t now = millis();
      if (now - lastOverflowLogMs >= 10000) {
        lastOverflowLogMs = now;
        Serial.println(F("ADC monitor: DMA buffer overflowed (samples lost once)"));
      }
    } else if (result != ESP_OK) {
      Serial.printf("ADC monitor: DMA read failed: %s\n", esp_err_to_name(result));
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    for (uint32_t offset = 0; offset + sizeof(adc_digi_output_data_t) <= bytesRead;
         offset += sizeof(adc_digi_output_data_t)) {
      adc_digi_output_data_t sample;
      memcpy(&sample, buffer + offset, sizeof(sample));
      if (sample.type1.channel != kAudioChannel) continue;

      AdcLevel::Reading reading;
      if (analyzer.addSample(sample.type1.data, reading)) publish(reading);

      // 20 kHz -> 10 kHz for the spectrum tap. Single writer; readers copy
      // well behind the write position, so no lock is needed.
      if (!havePairFirst) {
        pairFirst = sample.type1.data;
        havePairFirst = true;
      } else {
        havePairFirst = false;
        const uint32_t n = s_tapWritten;
        s_tap[n & (kTapSize - 1)] =
            static_cast<uint16_t>((pairFirst + sample.type1.data + 1) / 2);
        s_tapWritten = n + 1;
      }
    }
    s_tapUpdatedMs = millis();
  }
}

bool configureDma() {
  adc_digi_init_config_t initConfig = {};
  // ~400 ms of 20 kHz samples, so short CPU bursts (web server, display)
  // cannot overflow the driver's ring buffer.
  initConfig.max_store_buf_size = 16384;
  initConfig.conv_num_each_intr = 256;
  initConfig.adc1_chan_mask = kAdc1ChannelMask;
  initConfig.adc2_chan_mask = 0;
  esp_err_t result = adc_digi_initialize(&initConfig);
  if (result != ESP_OK) {
    Serial.printf("ADC monitor: DMA initialization failed: %s\n", esp_err_to_name(result));
    return false;
  }

  adc_digi_pattern_config_t pattern = {};
  pattern.atten = ADC_ATTEN_DB_12;
  pattern.channel = kAudioChannel;
  pattern.unit = 0; // unit INDEX (0 = ADC1), not the ADC_UNIT_1 enum value
  pattern.bit_width = SOC_ADC_DIGI_MAX_BITWIDTH; // ESP32 checks for the literal 12, not ADC_WIDTH_BIT_12

  adc_digi_configuration_t config = {};
  config.conv_limit_en = true; // required on ESP32 (IDF 4.4 adc_dma example)
  config.conv_limit_num = 250;
  config.pattern_num = 1;
  config.adc_pattern = &pattern;
  config.sample_freq_hz = kSampleRateHz;
  config.conv_mode = ADC_CONV_SINGLE_UNIT_1;
  config.format = ADC_DIGI_OUTPUT_FORMAT_TYPE1;
  result = adc_digi_controller_configure(&config);
  if (result != ESP_OK) {
    Serial.printf("ADC monitor: DMA configuration failed: %s\n", esp_err_to_name(result));
    return false;
  }

  result = adc_digi_start();
  if (result != ESP_OK) {
    Serial.printf("ADC monitor: DMA start failed: %s\n", esp_err_to_name(result));
    return false;
  }
  return true;
}

} // namespace

// Priority 12: above AsyncTCP (10) so web traffic cannot starve the DMA
// reader; the task only copies and sums samples and blocks on the driver.
bool begin() {
  if (!configureDma()) return false;
  if (xTaskCreatePinnedToCore(samplingTask, "AdcMonitor", 3072, nullptr, 12, nullptr, 0) != pdPASS) {
    adc_digi_stop();
    Serial.println(F("ADC monitor: could not create sampling task"));
    return false;
  }
  Serial.println(F("ADC monitor: sampling GPIO34 at 20 kHz"));
  return true;
}

Snapshot getSnapshot() {
  Snapshot snapshot;
  portENTER_CRITICAL(&s_snapshotMux);
  snapshot = s_snapshot;
  s_snapshot.clipped = false;
  portEXIT_CRITICAL(&s_snapshotMux);
  return snapshot;
}

bool copyRecentSamples(uint16_t *out, uint16_t count) {
  if (count > kTapSize / 2) return false;
  const uint32_t end = s_tapWritten;
  if (end < count || millis() - s_tapUpdatedMs > 500) return false;
  for (uint16_t i = 0; i < count; ++i) {
    out[i] = s_tap[(end - count + i) & (kTapSize - 1)];
  }
  return true;
}

uint16_t readSamples(uint32_t &cursor, uint16_t *out, uint16_t maxCount, uint32_t *lost) {
  const uint32_t end = s_tapWritten;
  if (cursor == 0 || end - cursor > kTapSize - 1024) {
    const uint32_t resync = end > 1024 ? end - 1024 : 0;
    if (cursor != 0 && lost != nullptr) *lost += resync - cursor;
    cursor = resync;
  }
  uint32_t available = end - cursor;
  if (available > maxCount) available = maxCount;
  for (uint32_t i = 0; i < available; ++i) out[i] = s_tap[(cursor + i) & (kTapSize - 1)];
  cursor += available;
  return static_cast<uint16_t>(available);
}

Snapshot getSnapshotPeek() {
  Snapshot snapshot;
  portENTER_CRITICAL(&s_snapshotMux);
  snapshot = s_snapshot;
  portEXIT_CRITICAL(&s_snapshotMux);
  return snapshot;
}

} // namespace AdcMonitor
