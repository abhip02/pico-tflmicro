# Robot5 model, motors and terminal inference implementation plan

> **For agentic workers:** Use superpowers:executing-plans to implement task by task.

**Goal:** Import the five-class model from origin/new-model and connect live UART EMG inference to motors and a computer terminal.

**Architecture:** Keep the branch's 52-sample backbone, pretrained five-class head and required on-device calibration together in emg_runtime. Add dedicated emg_robot5_ascii (monitor) and emg_robot5_drive_ascii (motors enabled) builds using existing UART transport and motor wiring. The existing MAV/RMS models and calibration tooling remain available.

**Tech Stack:** C++17, vendored TFLite Micro, Pico SDK, existing Python USB logger.

**Spec:** User request and clarification: new-model branch, five outputs, motor control, computer terminal only.

## Constraints and choices

- Import source commit d517d32 and retain original weight bytes. Do not merge over or discard pre-existing uncommitted work.
- Five class IDs: 0 STOP, 1 FIST (FWD), 2 OPEN (REV), 3 FLEX (L), 4 EXTEND (R).
- UART0 GP29 RX, 230400 baud, RAW 200 Hz int8 eight-channel ASCII; same pins and 0.1 motor power as existing driving code.
- Button A or a USB 'a' starts each three-second calibration recording. USB 's' stops and requires calibration to resume. Calibration survives USB monitor disconnect but not reboot.
- Require three consecutive movement decisions. Stop immediately on class 0, calibration, invalid input, lost/stale data, expired/failed inference. Reset interrupted calibration trials.
- Output five normalized scores, class, accepted/stable action, timing and drive mode. No OLED work. No hardware flashing without an attached identified device.
- Work in this checkout because the required motor and transport changes are uncommitted here; retain all user changes. Leave changes uncommitted.

## Approaches

Use a dedicated runtime target because the new convolutional backbone and calibrated head do not implement the old 16-feature classifier interface. Replacing only the old model bytes would mismatch inputs and omit the five-class head. Rewriting the imported model architecture would fail the requested use of the branch model.

## Review focus

- Five-class head must actually run; the .tflite backbone alone produces a 96-element embedding.
- Reversed motors, class-order mistakes, or stale movement after failures.
- Invalid tensor/model descriptors and failed/interrupted calibration cannot enable driving.
- Partial UART frames, counter resets, queued old bytes and inference overruns.
- Logger schema changes must retain compatibility with existing three/four-class firmware.

### Task 1: Import and validate the runtime

- [x] Import branch assets and record provenance.
- [x] Add host regressions for real model initialization, calibration, five finite normalized scores, invalid model rejection and interrupted/restarted calibration; observe failures.
- [x] Extend runtime with validated descriptors/tensor contract, five-score output, safe reset/failure behavior; retain trained weights and algorithms.
- [x] Run host runtime tests.

### Task 2: Connect motor control and UART firmware

- [x] Test five commands, reverse direction, stability and stream-loss stopping.
- [x] Add reverse motor mode and robot5 controller; dedicated UART/USB main with physical Button A and USB controls.
- [x] Add CMake targets and build scripts; cross-compile both variants.

### Task 3: Terminal and delivery

- [x] Add failing logger regression for all five class probabilities and motor command display.
- [x] Extend compatible logger; document calibration, flash artifacts and live commands.
- [x] Run host regressions, firmware builds and independent final review; record limits.

## Progress

- Located and fetched origin/new-model; user selected computer terminal only.
- No robot USB device is attached. Hardware calibration, inference latency and motion require a physical check.

- Host stream/robot5 suite: 16/16 passed, including real model calibration/head execution, production motor driver with GPIO/PWM shim and independent timer cutoff, expired result rejection, reset/resync and command controls.
- Serial logger: 4/4 passed with pyserial, including fragmented serial input and sending USB a/s controls through a pseudo-terminal. Older calibration suite: 25/25 passed.
- Final review found three material issues, fixed with checks: explicit delimiter resync after queue clears; 4 KiB stack fitting the RP2040 linker region; source-timestamp motor cutoff in an independent 10 ms timer interrupt.
- All six imported model assets verified byte-for-byte against source branch. No classification accuracy or physical timing claims are inferred from synthetic host tests.

- Both ARM targets linked successfully with Pico SDK 2.2.0 / GCC 12.2.1. Each ELF reports 258268 text bytes and 96312 BSS bytes. Validated both UF2 block tables, RP2040 family IDs, embedded five-score log header, distinct monitor/drive binaries, and exact imported backbone bytes. Artifacts and hashes: build/firmware/robot5-build.json. Firmware not flashed; no robot is connected.
