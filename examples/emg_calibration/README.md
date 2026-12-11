# Guided wearer calibration → live robot inference

From the repository root:

```bash
# Before demo day: install Python dependencies and warm both build caches.
scripts/emg-calibrate.sh prepare

# Identify the robot USB port.
scripts/emg-calibrate.sh ports

# During the demo: follow the terminal prompts; everything after recording is automatic.
scripts/emg-calibrate.sh run --robot-port /dev/cu.ROBOT
```

Replace the port name with the actual robot device. It can be omitted when exactly
one Pico robot is present. The program
refuses ambiguous discovery. The default firmware runs live inference with motors
off. Add **`--drive`** to build the existing fist/left/right gesture driving behavior;
the newly flashed robot can move as soon as gestures arrive. Keep its wheels
lifted for the initial hardware rehearsal. REST stops movement. Exiting the laptop
logger does not stop UART-driven motion.

## Hardware and setup requirements

- macOS or Linux, Python 3.10–3.13, CMake, and Docker Desktop/Engine. `prepare`
  installs requirements into `build/emg-venv`. It uses `uv` when available.
- The existing development image must be available. Build it once if necessary:
  `docker build -t pico-tflmicro-dev:local .devcontainer`. macOS defaults to the
  `desktop-linux` Docker context; override with `--docker-context NAME` or
  `DOCKER_CONTEXT`. Native compilation is supported with `--backend native`,
  `arm-none-eabi-gcc`, Ninja, and `PICO_SDK_PATH`.
- The normal data path is **armband → Bluetooth → nRF board → UART → robot**.
  Connect the **robot's USB cable** to the laptop for capture, flashing, and logging.
  Keep receiver TX → robot GP29/RX and common GND wired. No separate nRF USB data
  connection is required. The workflow automatically installs prepared motor-off
  firmware, enables its USB raw-data relay, then collects the incoming UART samples.
- The receiver UART must emit **every RAW eight-channel sample at 200 Hz**.
  Accepted lines:
  `counter,ch0,...,ch7` or `ch0,...,ch7`, with comma/space/tab separators and newline
  termination. Counter format is strongly preferred. The robot UART is fixed at
  230400 baud. The relay prefixes complete lines with `raw,` and stops the motors
  while capture is active. It reports UART loss/overflow instead of hiding it.
- The robot must initially run an `emg_stream_v2` firmware with Pico SDK USB
  1200-baud reset enabled. The existing stream/drive targets use SDK defaults;
  the new calibration target enables this explicitly. If it runs unrelated
  firmware, install `emg_stream_ascii.uf2` once using B/RESET. Subsequent runs
  require no button presses. Close Arduino Serial Monitor/screen/other loggers.
- Linux needs serial permissions, `findmnt`, `udevadm`, and automatic mounting of the RP2040 drive
  under `/media/$USER`, `/run/media/$USER`, or `/mnt`; macOS uses `/Volumes`.
  No native `picotool` installation or Docker USB passthrough is needed.

## What one run does

1. Checks the environment and identifies the robot. Resets it into BOOTSEL,
   correlates the new boot disk with that robot's USB serial or unchanged physical
   USB port (the RP2040 ROM bootloader exposes a different serial), and holds the mount
   open to prevent another disk at the same path from receiving its firmware.
   Automatically installs the prepared motor-off USB capture firmware, verifies
   it, and sends `CALIBRATE`. No button presses are needed during normal operation.
2. Prompts **REST, FIST, WRIST_EXTENSION, WRIST_FLEXION** in four rounds. Defaults
   are one second to settle and three seconds to hold: about **64 seconds**.
   Keep armband position fixed and match the RAW acquisition mode used live.
   Receiver status lines are ignored; numeric corruption, counter gaps/resets,
   interruptions, and an observed rate outside 160–240 Hz stop capture.
3. Parks the robot in BOOTSEL again while training. Uses repetitions 1–2 for
   training, 3 for early-stopping validation, and 4 for
   testing. With more repetitions, the last two are held out. Augments only the
   training trials with two gain/noise variants. No augmented or overlapping
   windows cross the repetition split. Retrains the small network and exports
   Keras, int8 TFLite, C++ weights/headers, metadata, and verification vectors.
4. Checks the held-out **quantized model and action policy**. Defaults require
   at least 85% overall accuracy, 70% recall for every class/action, and at most
   5% unintended movement on labeled REST. These are provisional demo gates,
   not evidence of general reliability. Failure preserves artifacts and stops
   before personalized firmware deployment. With `--drive`, also checks the
   actual three-confirmation stability policy on ordered held-out predictions.
   Additional data/repositioning may be necessary.
5. Compiles the exact robot classifier for the host and compares all exported
   reference windows with desktop int8 outputs (maximum difference: two steps).
   Checks C++ embedded weights against the TFLite file. Builds one firmware
   target using persistent caches, validates the RP2040 UF2, and verifies that
   its flash payload contains the exact model bytes.
6. Copies the UF2 to the selected boot drive, reconnects to the same robot,
   verifies model initialization, class count, motor mode, **model SHA-256**, and
   an actual live prediction. A successful file copy alone does not count.
7. Shows and records live predictions for 30 seconds. The robot continues doing
   inference afterwards. `--monitor-seconds 0` ends after deployment verification.

The run budget defaults to **480 seconds**, including bootstrap, capture, and build. Prepare
caches beforehand. The budget bounds work; it is not a guarantee of successful
calibration on every wearer. Timings and errors are saved in `session.json`.
The first host/ARM compilation is substantially slower than later runs. OS disk
writes can block independently of subprocess deadlines, so a stalled USB mount
can exceed the requested budget.

A software rehearsal on this Mac took **59.6 seconds** for augmented four-class
temporal training, acceptance checks (including driving stability), C++ verification,
and firmware generation with warm caches. This used existing recordings and
excluded wearer capture, both USB flashes, and hardware verification. It is an
engineering timing measurement, not a new-wearer accuracy result.

If the nRF also exposes full-rate raw USB samples, the alternate direct receiver
path remains available: `run --source receiver --emg-port /dev/cu.RECEIVER
--robot-port /dev/cu.ROBOT`. It skips the temporary USB relay firmware. `--baud`
changes the capture port's USB line coding, not the robot UART. Once-per-second
receiver diagnostics and prediction logs cannot substitute for raw samples.

## Choose the finalized architecture

```bash
scripts/emg-calibrate.sh run --architecture deep --drive
scripts/emg-calibrate.sh run --architecture temporal
```

`basic` is 16 → 32 → 16 → 4; `deep` adds a 16-unit layer; `temporal` uses 80 RAW
samples with 80 features and four outputs including REST. These choices reuse
the existing feature extractor/runtime. All sessions produce separate exports;
the checked-in models are not replaced.

For personalization from a finalized **four-class** model, add:

```bash
--initial-model build/your-final-model/emg_model.keras
```

The adjacent `metadata.json` must have identical labels/order, RAW mode, and
window/bin configuration. Select the matching architecture. This initializes
all layers from those weights and fine-tunes them on the new wearer; without it,
the small model is trained from scratch. Three-class temporal checkpoints cannot
initialize a four-class calibration model. Choose and rehearse the architecture,
epoch limit (`--epochs 80`), and augmentation count (`--copies 2`) before the demo.

## Offline rehearsal and recovery

```bash
# Complete training → validation → C++ verification → ARM build, without hardware.
scripts/emg-calibrate.sh run --recordings sample_data \
  --repetitions 25 --no-flash --output build/calibration/offline-rehearsal

# Retry from a previous capture without asking the wearer to repeat it.
scripts/emg-calibrate.sh run \
  --recordings build/calibration/PREVIOUS_SESSION/recordings \
  --robot-port /dev/cu.ROBOT
```

Each output directory must be new. The program preserves recordings, logs,
validation results, exports, and firmware when a stage fails or Ctrl-C is pressed.
If a previous run parked the robot and then failed, it remains in BOOTSEL:
reboot it once into the previous firmware before retrying the automatic workflow,
or manually copy the already validated session UF2 and inspect its startup log.
The script never flashes another device as a fallback. Live robot capture with
`--no-flash` requires capture-capable firmware already installed; it sends
`CALIBRATE` and leaves the robot stopped in capture mode afterwards. Direct
receiver capture with `--no-flash` does not control the robot; turn its motors/power
off separately before performing calibration gestures.

The software-only rehearsal uses existing recordings. Its held-out accuracy does
not demonstrate new-wearer performance, USB flashing reliability, or robot timing.
Rehearse the complete process with a new wearer on the actual hardware before
promising an eight-minute live demo.

## Tests

```bash
build/emg-venv/bin/python -m unittest discover -s examples/emg_calibration -p 'test_*.py'
build/emg-venv/bin/python -m unittest discover -s examples/emg_classifier -p 'test_*.py'
./scripts/test-emg-stream.sh
```

The automatic reset uses the Pico SDK's
[USB reset configuration](https://github.com/raspberrypi/pico-sdk/blob/2.1.0/src/rp2_common/pico_stdio_usb/include/pico/stdio_usb.h).
