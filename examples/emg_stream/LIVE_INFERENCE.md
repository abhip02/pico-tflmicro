# Run the partner's Myo stream through the model

Use **`build/firmware/emg_stream_ascii.uf2`** on the Pololu robot. This firmware
accepts the already-working SparkFun nRF52840 stream at **230400 baud, 8N1**:

```text
6788,-5,2,5,2,1,3,1,1
```

The first field is the sample counter. Only the following eight signed values
enter the model pipeline, in their original channel order. Lines end in LF;
CRLF, spaces and tabs are also accepted as sample delimiters. Eight-channel
lines without a counter are supported, but cannot detect missing sample indices.
No changes to your partner's nRF52840 firmware are needed for this format.

## Flash the robot

Keep the working nRF TX → robot **GP29/RX**, shared GND and 3.3 V connections.
Connect the **robot's USB port** to the Mac. Close the existing serial monitor.

1. Hold the robot's **B** button, tap **RESET**, then release B to enter USB boot mode.
2. Copy `build/firmware/emg_stream_ascii.uf2` onto the **RPI-RP2** drive.
   This replaces the passive UART monitor on the robot.
3. The robot restarts and its USB serial port reappears. The nRF continues
   running your partner's existing BLE receiver firmware.

The `emg_stream.uf2` and `emg_stream_usb.uf2` files expect a different binary
protocol; choose **`emg_stream_ascii.uf2`** for this setup. `hello_world` is the
unrelated sine-model demonstration. All EMG firmware variants hold the robot's
motor control pins low. Predictions do not move the wheels.

## Start the Mac logger

Run these commands from the repository root. The virtual environment is already
prepared on this Mac. On a fresh checkout, create it once:

```bash
python3 -m venv build/emg-serial-venv
build/emg-serial-venv/bin/python -m pip install pyserial==3.5
```

List the connected USB ports:

```bash
build/emg-serial-venv/bin/python examples/emg_stream/monitor_inference.py --list
```

Use the **robot's** `/dev/cu.usbmodem...` name from that list (not the nRF's USB
port). For example, if the robot appears as `/dev/cu.usbmodem1234`:

```bash
build/emg-serial-venv/bin/python examples/emg_stream/monitor_inference.py \
  --port /dev/cu.usbmodem1234
```

The logger prints the startup message, all events and status lines, and every
fourth prediction. It saves **every received prediction** to `predictions.csv`
and the original USB bytes to `console.log` under a new `build/emg-live/` session
directory. The exact paths are printed at launch. Use `--display-every 1` to see
every prediction, `--duration 30` for a 30-second capture, or Ctrl-C to stop.
`--output build/my-session` chooses a new output directory; existing directories
are refused to prevent overwriting a recording.

Example display (illustrative, not a measured live result):

```text
#    20  FIST              93.8%  activity= 17.20  stable=FIST              infer=  1.27 ms  sample=6977
```

The CSV includes the Mac receipt timestamp, robot uptime, inference number,
last source sample counter, winning class, confidence, activity, proposed and
stable actions, inference microseconds, and all three class probabilities.
USB log gaps and malformed prediction rows produce visible warnings. Raw bytes
are retained even when a row cannot be parsed. The Mac time is receipt time,
not the armband's sample timestamp. The partner's ASCII format has no timestamp.

For a basic console without Python, use `screen /dev/cu.usbmodem1234 230400`.
Only one logger/terminal should own the USB port at a time. The terminal's baud
setting is USB CDC line coding; firmware sets the physical UART to 230400.

## What a successful check looks like

- Startup: `emg_stream_v2`, `input=UART0_GP29`, `format=ASCII`, `baud=230400`,
  `model=OK`, `motors=OFF`. `mode=RAW` states the model's requirement; it cannot
  inspect your partner's Myo acquisition command.
- Once streaming: `state=RUNNING`, `counter=sender`, `buffered=40`,
  `samples_s` near **200**, and `inferences_s` near **20** after warmup.
  BLE batching can make individual one-second measurements fluctuate.
- `invalid`, `gaps`, `rx_overflows`, `uart_errors`, `old_bytes`,
  `skipped_windows` and `overruns` should stop increasing during a clean run.
  Startup mid-line can cause an initial invalid row. `resets` includes ordinary
  session starts and is not itself a fault. ASCII `packets` counts sample lines.
- `inference_us` is measured on the robot and includes feature extraction,
  quantization, model execution and decision logic. `overruns` counts calls
  taking at least 50 ms; it does not measure Bluetooth or USB latency.
- Briefly interrupt the incoming data: inference stops, the window is cleared,
  and a silent stream produces `event,stale,NO_ACTION` after 250 ms. After
  reconnection, 40 fresh consecutive samples are required again.

Test **rest → fist → rest → wrist extension → rest → wrist flexion**, holding
each state for a few seconds while recording. Look for repeatable label changes
and clean input health. A healthy input stream proves inference is running;
it does not by itself establish classification accuracy.

| Symptom | Check |
| --- | --- |
| Logger has no USB output | Correct robot port, flashed ASCII inference UF2, close other terminal. |
| `state=WAITING`, no samples | Existing nRF pairing, power and TX→GP29 wiring. |
| Bytes increase, `invalid` increases | Exactly eight signed integers in -128…127, optional leading uint32 counter, correct baud. |
| `gaps` increases, warmup repeats | Missing/duplicate/restarted sample counters or >100 ms receive pauses; inspect sender and link. |
| `skipped_windows` or `overruns` increases | On-device processing is falling behind; inspect measured inference time and input rate. |
| Label always FIST or another class at rest | The model has no trained rest class; inspect `action`/`stable_action` and validate with labeled recordings. |

## The pipeline and its limits

At the training rate of 200 Hz, a 40×8 rolling window covers 200 ms. Every
10 new samples (nominally 50 ms), the robot computes MAV for channels 0–7 and
RMS for channels 0–7, applies the training normalization, quantizes those
16 features using the model's input scale/zero point, and invokes the frozen
int8 model. The sample counter never becomes a feature. No retraining occurs.

The model classes are **FIST**, **WRIST_EXTENSION**, and **WRIST_FLEXION**.
`label` is the winning model class, even at rest. `action` applies the exported
0.8 confidence and approximately 5.0 activity thresholds. `stable_action`
requires three consecutive matching accepted decisions. `NO_ACTION` is a
provisional rejection rule, **not a trained rest class**. Softmax confidence
is a model score, not a verified probability of correct recognition.

Training was confirmed **RAW/unfiltered**. The receiver must use the same
Myo mode and channel order; armband orientation should match the recordings.
Signed values and a 200 Hz rate alone cannot verify acquisition mode or order.
ASCII has no checksum, source timestamp or explicit BLE-disconnect message:
syntax, range, counter and local timing checks cannot detect every corruption
or a receiver replaying old samples with new counters.

## Build and verify

```bash
./scripts/test-emg-stream.sh
DOCKER_CONTEXT=desktop-linux ./scripts/build-emg-robot-container.sh
```

The tests run the actual C++ ASCII parser/windowing/features/model against all
150 saved desktop reference windows, check cadence and interrupted streams,
and exercise console-to-CSV logging. Building creates UF2s without flashing.
Host tests do not measure target timing, live BLE reliability, or live gesture
accuracy. Those checks require the connected robot.

To replay an already captured robot console without hardware:

```bash
python3 examples/emg_stream/monitor_inference.py --input build/emg-live/SESSION/console.log
```

To replay ASCII samples through the actual model on the Mac after host tests:

```bash
"build/host-$(uname -s)-$(uname -m)/examples/emg_stream/emg_stream_replay" \
  --ascii path/to/armband-samples.txt
```
