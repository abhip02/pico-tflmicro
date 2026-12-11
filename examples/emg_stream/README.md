# Live Myo RAW classification on the Pololu 3pi+ 2040

**Using a partner's SparkFun firmware at 230400 baud with comma-separated ASCII?**
Use **`build/firmware/emg_stream_ascii.uf2`** and the
[live inference and USB logging guide](LIVE_INFERENCE.md). It accepts the
observed `counter,ch0,...,ch7` lines, strips the counter, runs the existing model,
and logs predictions. The [passive UART/CSV monitor](UART_MONITOR.md) remains
available for checking the data path without inference.

This example receives eight-channel RAW Myo data, buffers a rolling 200 ms
window, extracts the training features, and runs the exported int8 classifier
every 10 new samples (nominally 50 ms). It prints predictions and connection
diagnostics over USB. The **`emg_stream*` variants keep motors off**.
The **`emg_drive_ascii*` variants enable gesture driving**: fist goes straight,
flexion pivots left, and extension pivots right, after three matching predictions.
See [driving, stopping and tuning](LIVE_INFERENCE.md#drive-from-gestures).

The `hello_world` firmware remains a separate sine-model demo.

## Ready-to-use files

| Item | Purpose |
| --- | --- |
| `build/firmware/emg_stream_ascii.uf2` | Partner nRF52840 ASCII UART input at 230400 baud on GP29; use this for the current setup |
| `build/firmware/emg_drive_ascii.uf2` | Same ASCII input and model, with gesture-controlled motors |
| `build/firmware/emg_drive_ascii_deep.uf2` | Gesture driving with the extra-dense-layer model |
| [monitor_inference.py](monitor_inference.py) | Display live USB predictions and save every received prediction to CSV |
| [myo_nrf52840/myo_nrf52840.ino](myo_nrf52840/myo_nrf52840.ino) | SparkFun Pro nRF52840 Mini BLE receiver; [Arduino setup](myo_nrf52840/README.md) |
| [myo_sparthan/myo_sparthan.ino](myo_sparthan/myo_sparthan.ino) | Sparthan Myo BLE receiver and Serial Monitor/Plotter bring-up; [Arduino setup](myo_sparthan/README.md) |
| `build/firmware/emg_stream.uf2` | Robot firmware receiving binary packets on UART0, GP29 |
| `build/firmware/emg_stream_usb.uf2` | Robot firmware receiving the same packets over USB for bench testing |
| [esp32_sender/emg_uart_sender.h](esp32_sender/emg_uart_sender.h) | Adapter for your existing ESP32 BLE receiver |
| [esp32_sender/esp32_sender.ino](esp32_sender/esp32_sender.ino) | Artificial-data UART wiring test; does not implement BLE |
| [PROTOCOL.md](PROTOCOL.md) | Exact packet specification for other ESP32 implementations |
| [replay.py](replay.py) | Replay recorded CSVs or artificial data to a file or serial port |
| [model/metadata.json](model/metadata.json) | Model provenance, preprocessing, labels and evaluation limits |

UF2 files are build outputs under the repository root. Rebuild on a Mac with
Docker Desktop running:

```bash
./scripts/build-emg-robot-container.sh
```

Inside the dev container, or with the ARM compiler and `PICO_SDK_PATH` already
configured, use `./scripts/build-emg-robot.sh`. If Docker is running but the
default context cannot reach it, prefix the container command with
`DOCKER_CONTEXT=desktop-linux`. Building does not flash hardware.

## Test now, before the ESP32 link is available

Run the host tests; this needs CMake, a C++ compiler and Python 3, but no
TensorFlow Python installation, board, BLE connection or Docker:

```bash
./scripts/test-emg-stream.sh
```

Replay one existing recording through the exact C++ parser, buffering, feature
extraction and embedded model used by the robot:

```bash
python3 examples/emg_stream/replay.py \
  --csv sample_data/fist.csv --rep 21 --output build/fist-packets.bin
"build/host-$(uname -s)-$(uname -m)/examples/emg_stream/emg_stream_replay" \
  build/fist-packets.bin
```

Or substitute `--synthetic-seconds 5` for `--csv ... --rep ...` to test transport
without recordings. Artificial samples do not validate gesture accuracy.
The replay tool accepts `Channel_1` through `Channel_8` or `ch0` through `ch7`.
It resets between repetitions/trials/labels, index gaps and timestamp pauses.
It replays each contiguous run at a nominal 200 Hz; it does not reproduce BLE
arrival jitter. CSVs without boundary/index fields are treated as continuous.

To run on the actual robot before the ESP32 is ready:

1. Hold B, tap RESET, then release B. Copy **`emg_stream_usb.uf2`** onto `RPI-RP2`.
2. Install pyserial in a virtual environment:

   ```bash
   python3 -m venv build/emg-serial-venv
   build/emg-serial-venv/bin/python -m pip install pyserial
   ls /dev/cu.usbmodem*
   ```

3. Replay to the actual device name. Close any other serial terminal first:

   ```bash
   build/emg-serial-venv/bin/python examples/emg_stream/replay.py \
     --csv sample_data/fist.csv --rep 21 --port /dev/cu.usbmodemXXXX
   ```

The sender prints the robot's replies. USB replay exercises robot inference;
it does not validate the UART wiring or Myo acquisition. Flash **`emg_stream.uf2`**
when moving to ESP32 input. UART input and USB test input are separate firmware
variants; there is no automatic input switching.

## Connect when the ESP32 is ready

Use these signal connections on the robot's mid expansion header:

| ESP32 WROOM-32 | Pololu 3pi+ 2040 | Purpose |
| --- | --- | --- |
| GPIO17, UART2 TX | GP29, UART0 RX | Required EMG data |
| GND | GND | Required shared reference |
| GPIO16, UART2 RX | GP28, UART0 TX | Optional future return channel; firmware currently sends no UART replies |

Use **115200 baud, 8 data bits, no parity, 1 stop bit**, no flow control.
Both ends use 3.3 V logic. UART debug text belongs on ESP32 `Serial`, not
`Serial2`. The eight EMG channels are serialized; they do not need eight wires.
Use GPIO labels rather than physical pin numbers on a generic 30-pin board.

For bench testing, power the ESP32 by USB-C and the robot normally, with only
the signal/ground wires joined. For battery operation, verify the exact ESP32
board's 3V3 power-input support before using the robot's regulated 3V3 rail.
Pololu specifies up to 1.5 A available under typical battery-powered conditions.
Do not feed raw battery/motor voltage into a GPIO or 3V3 pin, or power the ESP32
simultaneously from its USB port and the robot rail without a verified power
isolation circuit. Mount the board on insulated supports and secure the wires.

Manufacturer references: [Pololu UART pins](https://www.pololu.com/docs/0J86/6.10),
[Pololu power](https://www.pololu.com/docs/0J86/6.7),
[ESP32 UART API](https://docs.espressif.com/projects/arduino-esp32/en/latest/api/serial.html).

## Integrate with the ESP32 BLE code

Copy **both** `emg_uart_sender.h` and `emg_protocol.h` from `esp32_sender/`
into the working Arduino sketch directory. The provided artificial-data sketch
shows setup and polling. In your real BLE implementation:

```cpp
#include "emg_uart_sender.h"
EmgUartSender robot;  // global object

// setup():
robot.begin();

// On each successful Myo connection, before delivering EMG notifications:
robot.connected();

// On EVERY 16-byte EMG notification, from each of the four characteristics:
robot.notification(data, length);

// On BLE disconnection or a known acquisition interruption:
robot.disconnected();

// loop(), called frequently:
robot.poll();
```

These are integration snippets for the corresponding callbacks, not a complete
BLE sketch. Calls must run in task context, not an ISR. Call connection and EMG
callbacks in their actual event order. `notification()` queues data quickly;
`poll()` performs UART writes. Queue loss advances the sample sequence so the
robot detects missing samples. Monitor `robot.dropped()` on the ESP32 console.

Configure the Myo as **RAW/unfiltered**, confirmed by the user for these
recordings. Use the Myo BLE GATT service, subscribe to **all four** EMG
characteristics, and retain both eight-byte samples from each notification.
The Myo set-mode command for RAW with IMU and built-in classification disabled
is `01 03 03 00 00`, written to characteristic
`d5060401-a904-deb9-4748-2c7f4a124842`. EMG service is
`d5060005-a904-deb9-4748-2c7f4a124842`; notification characteristic prefixes are
`d5060105`, `d5060205`, `d5060305`, `d5060405`, with the same UUID suffix.
Connection/discovery, subscriptions, sleep behavior and reconnection belong to
your BLE implementation. [Myo manufacturer's protocol](https://github.com/thalmiclabs/myo-bluetooth/blob/master/myohw.h)

## What the robot reports

Open the robot's USB serial port at 115200 after flashing UART firmware:

```bash
screen /dev/cu.usbmodemXXXX 115200
```

The startup line identifies `UART0_GP29` or `USB_TEST`, `format`, `baud`, `mode=RAW`,
`motors=OFF` (diagnostic) or `motors=ENABLED` (driving),
model initialization and actual target tensor-arena use. Prediction lines are:

```text
prediction,number,uptime_ms,last_sample,label,confidence,activity,action,stable_action,inference_us,p_FIST,p_WRIST_EXTENSION,p_WRIST_FLEXION,p_REST
```

`label` is the highest-scoring model class. A `REST` prediction maps to
`NO_ACTION`. `action` also applies the exported confidence and activity
thresholds. `stable_action` requires three consecutive matching nonzero actions
to start or switch movement; it holds the previous confirmed action while a
different gesture is pending. Rejection clears it immediately. In steady data,
three decisions span 100 ms after the first decision. Driving firmware applies
`stable_action` to the wheels and reports `drive_mode,STRAIGHT`, `LEFT`, `RIGHT`,
or `STOPPED` when it changes. Status also includes `drive_mode=...`.

Once per second, status shows accepted samples/packets, buffered samples, invalid
packets, discontinuities, stale events, receive overflows, UART errors, discarded
old bytes, skipped windows and inferences taking at least 50 ms. Expected steady
input is about 200 samples per second (100 two-sample binary packets or 200
ASCII sample lines). Status includes `samples_s` and `inferences_s`. First prediction
requires 40 samples (~200 ms); subsequent predictions require 10 new samples.
Actual end-to-end latency includes BLE, UART, inference and optional stability.

UART interrupts continue receiving while inference runs. Each queued byte keeps
its local receive time. Data queued for over 100 ms is discarded. Packet gaps
over 100 ms, sequence discontinuities, corruption and reconnects clear the
window; no prediction occurs until it has filled again. No data for 250 ms
causes `event,stale,NO_ACTION`. These are initial engineering timeout settings
in `stream.h`, to validate with the real BLE link. If processing falls behind,
only the latest complete window is retained and skipped windows are counted.
Driving firmware stops and clears its confirmations on these resets, inference
failure, or expired results; movement requires a new confirmation streak.

## Model and validation limits

**Best live model so far.** The wearer reported the strongest live performance
with the original three-class model trained on fist, wrist extension, and wrist
flexion. Use it as the reference for future live comparisons. The local Keras
and int8 TFLite exports are in `build/emg-recorded-actions/model/`.
The matching int8 model is in
[commit `3151596`](https://github.com/abhip02/pico-tflmicro/tree/3151596/examples/emg_stream/model).

The [deployed model](model/metadata.json) uses all four RAW recordings in
`sample_data/`. The metadata records the training command, recording hashes,
model hash, and metrics.

The model takes `[1,16]` int8 MAV/RMS features and returns `[1,4]` int8 scores
in this order: `FIST`, `WRIST_EXTENSION`, `WRIST_FLEXION`, `REST`. The trained
`REST` class maps to `NO_ACTION`, which is also the fallback for low confidence
or activity.

The held-out repetitions yielded 99.69% int8 window accuracy and 482/482
correct rest windows. The decision policy issued zero movement actions on those
rest windows. This evaluation holds out repetitions from the supplied recordings.
Live accuracy on a new wearer or recording session remains unverified.

`verification.csv` contains recorded EMG windows and desktop reference scores;
handle it like the source recordings. Tests exercise the full packet-to-model
path and permit at most two output quantization steps of difference. They do
not establish live BLE reliability, physical wiring, target inference timing,
gesture accuracy after repositioning, or safe motor behavior. Measure those on
the connected hardware before adding gesture-to-wheel commands.
