# ESP32 sender handoff

The robot expects the binary frames in [PROTOCOL.md](../PROTOCOL.md), on UART2
TX GPIO17 at 115200 baud, 8N1. Connect TX to robot GP29 and join GND.
Optional return wiring is robot GP28 to ESP32 GPIO16. Keep USB debug messages
on `Serial`; `Serial2` is exclusively for binary robot packets.

`esp32_sender.ino` is an **artificial-data wiring test**, not a BLE implementation.
Open it in Arduino IDE, select your ESP32 WROOM-32 board (commonly `ESP32 Dev
Module`), and build/upload it when you are ready to test wiring. It generates
two eight-channel samples every 10 ms. Never use its predictions as evidence of
Myo gesture accuracy.

For the actual BLE receiver, copy `emg_uart_sender.h` and `emg_protocol.h` into
your existing sketch and add a global `EmgUartSender robot;`:

| Where | Call |
| --- | --- |
| `setup()` | `robot.begin();` |
| New Myo stream, before EMG callbacks | `robot.connected();` |
| Each 16-byte EMG notification | `robot.notification(data, length);` |
| Disconnection or known loss of acquisition continuity | `robot.disconnected();` |
| `loop()`, frequently | `robot.poll();` |

Configure Myo for **RAW/unfiltered at 200 Hz**, subscribe to all four EMG
notification characteristics, and forward each notification exactly once.
Keep the original channel order and both samples. Call these from task context
in the BLE event order, not from an ISR. `notification()` queues a copy, so the
original BLE buffer can be released when the callback returns.

The adapter assigns a new stream ID on reconnect, keeps sample sequence numbers,
adds CRC, drops data queued longer than 100 ms, and avoids UART writes inside
the BLE callback. Inspect `robot.dropped()` through your USB console to detect
ESP32 queue pressure. Its connection callbacks do not connect to Myo themselves.

The robot firmware holds the motors off and reports its predictions over its
own USB serial port. Host tests validate the shared encoder/parser/model path;
the Arduino adapter and physical BLE/UART connection still need board testing.
