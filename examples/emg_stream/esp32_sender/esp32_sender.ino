#include "emg_uart_sender.h"

// Wiring/transport test only: artificial 200 Hz data. This sketch does not
// connect to Myo. Integrate emg_uart_sender.h into your working BLE sketch.
EmgUartSender robot;
uint32_t next_pair_us;
uint32_t sample_index = 0;
void setup() {
  Serial.begin(115200);
  robot.begin(); robot.connected(); next_pair_us = micros();
  Serial.println("ARTIFICIAL EMG transport test; UART2 TX=17 RX=16");
}
void loop() {
  const uint32_t now = micros();
  if (static_cast<int32_t>(now - next_pair_us) >= 0) {
    // Do not conceal a long loop stall by fabricating a burst of old data.
    if (static_cast<uint32_t>(now - next_pair_us) > 100000) {
      robot.connected(); next_pair_us = now;
    }
    int8_t pair[2][8];
    for (int s = 0; s < 2; ++s, ++sample_index)
      for (int c = 0; c < 8; ++c)
        pair[s][c] = static_cast<int8_t>(static_cast<int>((sample_index + c * 11) % 81) - 40);
    robot.notification(reinterpret_cast<const uint8_t*>(pair), sizeof(pair));
    next_pair_us += 10000;
  }
  robot.poll();
  delay(1);
}
