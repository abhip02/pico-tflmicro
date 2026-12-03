#include "src/sparthan_myo/myo.h"
#include <esp_arduino_version.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#if ESP_ARDUINO_VERSION_MAJOR != 2
#error "Use esp32 by Espressif Systems version 2.0.17 for this Sparthan Myo sketch."
#endif

// false: Serial Monitor connection diagnostics, rate, and latest eight channels.
// true: Serial Plotter, both samples of every notification as eight signed values.
constexpr bool kPlotterOnly = false;
armband myo;

constexpr size_t kQueueSize = 64;
StaticQueue_t queueState;
alignas(myohw_emg_data_t) uint8_t queueStorage[kQueueSize * sizeof(myohw_emg_data_t)];
QueueHandle_t emgQueue;
std::atomic<uint32_t> packets[4]{};
std::atomic<uint32_t> badLengths{0}, queueDrops{0}, lastPacketMs{0};
std::atomic<bool> accepting{false};
uint32_t lastReportMs = 0;
uint32_t previousPackets[4] = {};
int8_t latest[8] = {};

void restartReceiver(const char* reason) {
  accepting = false;
  if (!kPlotterOnly) {
    Serial.println(reason);
    Serial.println("Restarting ESP32 to scan again...");
  }
  delay(1000);
  ESP.restart();
}

void receiveEmg(unsigned characteristic, uint8_t* bytes, size_t length) {
  if (!accepting.load()) return;
  if (length != sizeof(myohw_emg_data_t)) {
    ++badLengths;
    return;
  }
  myohw_emg_data_t pair;
  memcpy(&pair, bytes, sizeof(pair));
  ++packets[characteristic];
  lastPacketMs = millis();
  // The Bluetooth callback only copies data. Serial output runs in loop().
  if (xQueueSend(emgQueue, &pair, 0) != pdTRUE) ++queueDrops;
}

void printSample(const int8_t* sample) {
  for (int channel = 0; channel < myohw_num_emg_sensors; ++channel) {
    if (channel) Serial.print('\t');
    Serial.print(static_cast<int>(sample[channel]));
  }
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  emgQueue = xQueueCreateStatic(kQueueSize, sizeof(myohw_emg_data_t),
                               queueStorage, &queueState);
  myo.debug = !kPlotterOnly;
  if (!kPlotterOnly) Serial.println("Sparthan Myo: scanning for armband...");
  // Upstream connect() scans repeatedly until it detects a Myo.
  myo.connect();
  if (!myo.connected || !myo.pClient) {
    restartReceiver("Myo connection failed.");
    return;
  }

  auto* control = myo.pClient->getService(BLEUUID("d5060001-a904-deb9-4748-2c7f4a124842"));
  auto* emg = myo.pClient->getService(BLEUUID("d5060005-a904-deb9-4748-2c7f4a124842"));
  auto* command = control ? control->getCharacteristic(BLEUUID("d5060401-a904-deb9-4748-2c7f4a124842")) : nullptr;
  if (!command || !emg || !(command->canWrite() || command->canWriteNoResponse())) {
    restartReceiver("Required Myo GATT service/command missing.");
    return;
  }

  // Stop any prior stream while all four subscriptions are configured.
  myo.set_myo_mode(myohw_emg_mode_none, myohw_imu_mode_none,
                   myohw_classifier_mode_disabled);
  myo.set_sleep_mode(myohw_sleep_mode_never_sleep);
  const char* uuids[4] = {
    "d5060105-a904-deb9-4748-2c7f4a124842",
    "d5060205-a904-deb9-4748-2c7f4a124842",
    "d5060305-a904-deb9-4748-2c7f4a124842",
    "d5060405-a904-deb9-4748-2c7f4a124842"
  };
  for (unsigned i = 0; i < 4; ++i) {
    auto* characteristic = emg->getCharacteristic(BLEUUID(uuids[i]));
    if (!myo.connected || !characteristic || !characteristic->canNotify() ||
        !characteristic->getDescriptor(BLEUUID(uint16_t(0x2902)))) {
      restartReceiver("Missing EMG notification characteristic/descriptor.");
      return;
    }
    // Upstream emg_notification() returns only EMG0. Register each separately.
    // registerForNotify() also enables this characteristic's CCCD.
    characteristic->registerForNotify(
      [i](BLERemoteCharacteristic*, uint8_t* data, size_t size, bool) {
        receiveEmg(i, data, size);
      });
  }

  lastPacketMs = millis();
  lastReportMs = millis();
  accepting = true;
  myo.set_myo_mode(myohw_emg_mode_send_emg_raw, myohw_imu_mode_none,
                   myohw_classifier_mode_disabled);
  if (!kPlotterOnly) {
    Serial.println("RAW mode requested; waiting for EMG on all four characteristics.");
    Serial.println("Expected: about 200 samples/s, 100 packets/s total, about 25 packets/s on each EMG characteristic.");
  }
}

void loop() {
  if (!myo.connected) {
    restartReceiver("Myo disconnected.");
    return;
  }
  myohw_emg_data_t pair;
  for (size_t i = 0; i < kQueueSize && xQueueReceive(emgQueue, &pair, 0) == pdTRUE; ++i) {
    // Keep both samples in their original order; each has eight signed channels.
    if (kPlotterOnly) {
      printSample(pair.sample1);
      printSample(pair.sample2);
    }
    memcpy(latest, pair.sample2, sizeof(latest));
  }

  const uint32_t now = millis();
  if (static_cast<uint32_t>(now - lastPacketMs.load()) > 3000) {
    restartReceiver("No valid EMG for 3 seconds; check armband and subscriptions.");
    return;
  }
  const uint32_t elapsed = now - lastReportMs;
  if (!kPlotterOnly && elapsed >= 1000) {
    uint32_t delta[4], total = 0;
    for (unsigned i = 0; i < 4; ++i) {
      const uint32_t count = packets[i].load();
      delta[i] = count - previousPackets[i];
      previousPackets[i] = count;
      total += delta[i];
    }
    Serial.printf("samples/s=%.1f packets=[%lu,%lu,%lu,%lu] bad=%lu dropped=%lu\n",
                  2000.0 * total / elapsed,
                  static_cast<unsigned long>(delta[0]), static_cast<unsigned long>(delta[1]),
                  static_cast<unsigned long>(delta[2]), static_cast<unsigned long>(delta[3]),
                  static_cast<unsigned long>(badLengths.load()),
                  static_cast<unsigned long>(queueDrops.load()));
    Serial.print("latest: ");
    printSample(latest);
    lastReportMs = now;
  }
  delay(1);
}
