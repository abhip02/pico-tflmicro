#include <bluefruit.h>
#include <Adafruit_TinyUSB.h>
#include <atomic>
#include "src/myo_protocol/myo_bluetooth.h"

#ifndef ARDUINO_SPARKFUN_NRF52840_MINI
#error "Select SparkFun Pro nRF52840 Mini using the supplied board_support files."
#endif

// false: connection/rate diagnostics and latest eight channels, once per second.
// true: eight signed values per sample for Serial Plotter, at the full input rate.
constexpr bool kPlotterOnly = false;
constexpr uint32_t kStallMs = 3000;
constexpr size_t kQueueSize = 64;

BLEClientService controlService("d5060001-a904-deb9-4748-2c7f4a124842");
BLEClientCharacteristic commandCharacteristic("d5060401-a904-deb9-4748-2c7f4a124842");
BLEClientService emgService("d5060005-a904-deb9-4748-2c7f4a124842");
BLEClientCharacteristic emg0("d5060105-a904-deb9-4748-2c7f4a124842");
BLEClientCharacteristic emg1("d5060205-a904-deb9-4748-2c7f4a124842");
BLEClientCharacteristic emg2("d5060305-a904-deb9-4748-2c7f4a124842");
BLEClientCharacteristic emg3("d5060405-a904-deb9-4748-2c7f4a124842");
BLEClientCharacteristic* emgCharacteristics[] = { &emg0, &emg1, &emg2, &emg3 };

StaticQueue_t queueState;
alignas(myohw_emg_data_t) uint8_t queueStorage[kQueueSize * sizeof(myohw_emg_data_t)];
QueueHandle_t emgQueue;
std::atomic<uint16_t> connectionHandle{BLE_CONN_HANDLE_INVALID};
std::atomic<bool> setupPending{false}, accepting{false};
std::atomic<uint32_t> generation{0}, packets[4]{}, badLengths{0}, queueDrops{0}, lastPacketMs{0};
std::atomic<int> disconnectReason{-1};
uint32_t previousPackets[4] = {}, lastReportMs = 0;
int8_t latest[8] = {};

void logMessage(const char* message) {
  if (!kPlotterOnly && Serial) Serial.println(message);
}

void scanCallback(ble_gap_evt_adv_report_t* report) {
  // The UUID filter ensures this is a Myo advertisement. No hard-coded MAC.
  if (!Bluefruit.Central.connect(report)) Bluefruit.Scanner.resume();
}

void connectCallback(uint16_t handle) {
  accepting = false;
  connectionHandle = handle;
  ++generation;
  setupPending = true;  // Discovery and command writes run from loop().
}

void disconnectCallback(uint16_t handle, uint8_t reason) {
  (void) handle;
  accepting = false;
  connectionHandle = BLE_CONN_HANDLE_INVALID;
  ++generation;
  disconnectReason = reason;
  // Bluefruit's restartOnDisconnect(true) resumes scanning.
}

void emgCallback(BLEClientCharacteristic* characteristic, uint8_t* bytes, uint16_t length) {
  if (!accepting.load() || characteristic->connHandle() != connectionHandle.load()) return;
  if (length != sizeof(myohw_emg_data_t)) {
    ++badLengths;
    return;
  }
  for (unsigned i = 0; i < 4; ++i) {
    if (characteristic == emgCharacteristics[i]) {
      ++packets[i];
      break;
    }
  }
  lastPacketMs = millis();
  // Called directly from the BLE task, not an ISR. Preserve BLE arrival order
  // by bypassing deferred notification callbacks; never print or wait here.
  myohw_emg_data_t pair;
  memcpy(&pair, bytes, sizeof(pair));
  if (xQueueSend(emgQueue, &pair, 0) != pdTRUE) ++queueDrops;
}

bool writeCommand(const uint8_t* bytes, uint16_t length) {
  const uint8_t properties = commandCharacteristic.properties();
  if (properties & CHR_PROPS_WRITE) {
    return commandCharacteristic.write_resp(bytes, length) == length;
  }
  if (properties & CHR_PROPS_WRITE_WO_RESP) {
    return commandCharacteristic.write(bytes, length) == length;
  }
  return false;
}

bool configureMyo(uint16_t handle, uint32_t session) {
  accepting = false;
  xQueueReset(emgQueue);
  memset(latest, 0, sizeof(latest));
  for (unsigned i = 0; i < 4; ++i) {
    packets[i] = 0;
    previousPackets[i] = 0;
  }
  logMessage("Myo connected; discovering services...");
  if (!controlService.discover(handle) || !commandCharacteristic.discover()) {
    logMessage("Myo control service/command discovery failed.");
    return false;
  }
  const uint8_t stop[] = {myohw_command_set_mode, 3, myohw_emg_mode_none,
                         myohw_imu_mode_none, myohw_classifier_mode_disabled};
  const uint8_t awake[] = {myohw_command_set_sleep_mode, 1, myohw_sleep_mode_never_sleep};
  if (!writeCommand(stop, sizeof(stop)) || !writeCommand(awake, sizeof(awake))) {
    logMessage("Myo stop/sleep command failed.");
    return false;
  }
  if (!emgService.discover(handle)) {
    logMessage("Myo EMG service discovery failed.");
    return false;
  }
  for (auto* characteristic : emgCharacteristics) {
    if (!characteristic->discover() || !characteristic->enableNotify()) {
      logMessage("Could not discover/subscribe to all four EMG characteristics.");
      return false;
    }
  }
  if (session != generation.load() || connectionHandle.load() != handle) return false;
  lastPacketMs = millis();
  lastReportMs = millis();
  accepting = true;
  const uint8_t raw[] = {myohw_command_set_mode, 3, myohw_emg_mode_send_emg_raw,
                        myohw_imu_mode_none, myohw_classifier_mode_disabled};
  if (!writeCommand(raw, sizeof(raw)) || session != generation.load()) {
    accepting = false;
    logMessage("RAW mode command failed or connection changed.");
    return false;
  }
  logMessage("RAW mode requested; waiting for data on all four characteristics.");
  logMessage("Expected: about 200 samples/s; packets=[25,25,25,25] per second.");
  return true;
}

void printSample(const int8_t* sample) {
  for (unsigned channel = 0; channel < 8; ++channel) {
    if (channel) Serial.print('\t');
    Serial.print(static_cast<int>(sample[channel]));
  }
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  const uint32_t started = millis();
  while (!Serial && millis() - started < 3000) delay(10);
  emgQueue = xQueueCreateStatic(kQueueSize, sizeof(myohw_emg_data_t), queueStorage, &queueState);
  Bluefruit.configCentralConn(23, 6, 1, 8); // 16-byte EMG fits the default ATT MTU.
  if (!Bluefruit.begin(0, 1)) { // zero peripheral links, one BLE central link
    logMessage("BLE startup failed; check S140 SoftDevice version.");
    while (true) delay(1000);
  }
  Bluefruit.setName("SparkFun-Myo-Receiver");
  Bluefruit.autoConnLed(false);
  Bluefruit.Central.setConnInterval(6, 12); // 7.5 to 15 ms, units of 1.25 ms
  controlService.begin();
  commandCharacteristic.begin(&controlService);
  emgService.begin();
  for (auto* characteristic : emgCharacteristics) {
    characteristic->begin(&emgService);
    characteristic->setNotifyCallback(emgCallback, false);
  }
  Bluefruit.Central.setConnectCallback(connectCallback);
  Bluefruit.Central.setDisconnectCallback(disconnectCallback);
  Bluefruit.Scanner.setRxCallback(scanCallback);
  Bluefruit.Scanner.restartOnDisconnect(true);
  Bluefruit.Scanner.setInterval(160, 80);
  Bluefruit.Scanner.filterUuid(controlService.uuid);
  Bluefruit.Scanner.useActiveScan(false);
  logMessage("SparkFun nRF52840: scanning for Myo...");
  Bluefruit.Scanner.start(0);
}

void loop() {
  const int reason = disconnectReason.exchange(-1);
  if (reason >= 0 && !kPlotterOnly && Serial) {
    Serial.print("Myo disconnected, reason=0x");
    Serial.println(reason, HEX);
    Serial.println("Scanning again...");
  }
  if (setupPending.exchange(false)) {
    const uint16_t handle = connectionHandle.load();
    const uint32_t session = generation.load();
    if (handle != BLE_CONN_HANDLE_INVALID && !configureMyo(handle, session)) {
      accepting = false;
      if (session == generation.load()) Bluefruit.disconnect(handle);
    }
  }
  if (!accepting.load() || connectionHandle.load() == BLE_CONN_HANDLE_INVALID) {
    delay(10);
    return;
  }
  myohw_emg_data_t pair;
  for (size_t i = 0; i < kQueueSize && xQueueReceive(emgQueue, &pair, 0) == pdTRUE; ++i) {
    if (kPlotterOnly && Serial) {
      printSample(pair.sample1);
      printSample(pair.sample2);
    }
    memcpy(latest, pair.sample2, sizeof(latest));
  }
  // Read the callback timestamp first so it cannot be newer than our "now".
  const uint32_t lastReceived = lastPacketMs.load();
  const uint32_t now = millis();
  if (static_cast<uint32_t>(now - lastReceived) > kStallMs) {
    logMessage("No valid EMG for 3 seconds; reconnecting.");
    accepting = false;
    Bluefruit.disconnect(connectionHandle.load());
    return;
  }
  if (!kPlotterOnly && now - lastReportMs >= 1000) {
    uint32_t counts[4], total = 0;
    for (unsigned i = 0; i < 4; ++i) {
      const uint32_t count = packets[i].load();
      counts[i] = count - previousPackets[i];
      previousPackets[i] = count;
      total += counts[i];
    }
    if (Serial) {
      Serial.print("samples/s="); Serial.print(2000.0f * total / (now - lastReportMs), 1);
      Serial.print(" packets=[");
      for (unsigned i = 0; i < 4; ++i) {
        if (i) Serial.print(',');
        Serial.print(counts[i]);
      }
      Serial.print("] bad="); Serial.print(badLengths.load());
      Serial.print(" dropped="); Serial.println(queueDrops.load());
      Serial.print("latest: "); printSample(latest);
    }
    lastReportMs = now;
  }
  delay(1);
}
