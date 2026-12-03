#ifndef EMG_UART_SENDER_H_
#define EMG_UART_SENDER_H_
#include <Arduino.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include "emg_protocol.h"

// Call begin() in setup(), poll() from loop(), and the other methods from
// serialized BLE task callbacks (NOT from an interrupt). Queued UART writes
// keep the BLE callback short. Keep this object global/static.
class EmgUartSender {
 public:
  void begin() {
    mutex_ = xSemaphoreCreateMutexStatic(&mutex_storage_);
    queue_ = xQueueCreateStatic(kQueueSize, sizeof(emg_stream::Packet), queue_storage_, &queue_state_);
    Serial2.begin(115200, SERIAL_8N1, 16, 17);
  }
  void connected() {
    xSemaphoreTake(mutex_, portMAX_DELAY);
    active_ = true; session_ = esp_random(); sequence_ = 0;
    xQueueReset(queue_); QueueControl(emg_stream::PacketType::kReset);
    xSemaphoreGive(mutex_);
  }
  void disconnected() {
    xSemaphoreTake(mutex_, portMAX_DELAY);
    active_ = false;
    xQueueReset(queue_); QueueControl(emg_stream::PacketType::kDisconnect);
    xSemaphoreGive(mutex_);
  }
  // Feed each full 16-byte notification once, in callback order. No text,
  // rectification, channel permutation, or conversion to unsigned readings.
  bool notification(const uint8_t* bytes, size_t length) {
    const uint32_t received = micros();
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (!active_) { xSemaphoreGive(mutex_); return false; }
    if (length != 16) {
      // Unknown loss: start a new stream rather than concatenate across it.
      session_ = esp_random(); sequence_ = 0;
      xQueueReset(queue_); QueueControl(emg_stream::PacketType::kReset);
      xSemaphoreGive(mutex_); return false;
    }
    emg_stream::Packet p;
    p.stream_id = session_; p.sequence = sequence_; p.source_us = received;
    memcpy(p.samples, bytes, 16);
    sequence_ += 2;  // Advance even if dropped: receiver detects the gap.
    const bool sent = xQueueSend(queue_, &p, 0) == pdTRUE;
    if (!sent) ++dropped_;
    xSemaphoreGive(mutex_);
    return sent;
  }
  void poll() {
    // Bounded batch; return regularly to the rest of the ESP32 application.
    for (int i = 0; i < 8; ++i) {
      emg_stream::Packet p;
      if (xQueueReceive(queue_, &p, 0) != pdTRUE) break;
      if (p.type == emg_stream::PacketType::kData &&
          static_cast<uint32_t>(micros() - p.source_us) > 100000) {
        xSemaphoreTake(mutex_, portMAX_DELAY); ++dropped_; xSemaphoreGive(mutex_);
        continue;
      }
      uint8_t encoded[emg_stream::kPacketBytes]; emg_stream::Encode(p, encoded);
      Serial2.write(encoded, sizeof(encoded));
    }
  }
  uint32_t dropped() {
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const uint32_t result = dropped_; xSemaphoreGive(mutex_); return result;
  }
 private:
  void QueueControl(emg_stream::PacketType type) {
    emg_stream::Packet p; p.type = type; p.count = 0;
    p.stream_id = session_; p.sequence = sequence_; p.source_us = micros();
    xQueueSend(queue_, &p, 0);
  }
  static constexpr int kQueueSize = 32;
  alignas(emg_stream::Packet) uint8_t queue_storage_[kQueueSize * sizeof(emg_stream::Packet)];
  StaticQueue_t queue_state_;
  StaticSemaphore_t mutex_storage_;
  QueueHandle_t queue_ = nullptr;
  SemaphoreHandle_t mutex_ = nullptr;
  bool active_ = false;
  uint32_t session_ = 0, sequence_ = 0, dropped_ = 0;
};
#endif
