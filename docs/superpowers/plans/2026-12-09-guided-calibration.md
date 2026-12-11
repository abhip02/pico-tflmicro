# Guided EMG calibration implementation plan

> **For agentic workers:** Use superpowers:executing-plans to implement task by task.

**Goal:** One terminal command records a new wearer, augments and trains four classes, validates the exported model, builds and flashes the Pololu robot, and displays live predictions.

**Architecture:** Python CLI with capture, training validation, and deployment modules. Reuse the existing trainer and C++ classifier. A dedicated CMake target consumes a session's model directory; persistent native/Docker caches avoid rebuilding the runtime. Each run retains recordings, model, checks, UF2, logs, and timings.

**Tech stack:** Python 3.10+, NumPy, TensorFlow 2.20, pyserial, CMake/Ninja, Pico SDK, existing Docker image.

**Spec:** User's request in this conversation and the requirements below. Execution is authorized by “build out the entire framework.”

## Requirements and decisions

- Terminal prompts, RAW 200 Hz eight-channel ASCII, optional sample counter; explicit ports override conservative auto-detection. User clarified armband Bluetooth → nRF → robot; default capture relays incoming UART over the robot USB. Prepared motor-off capture firmware is flashed automatically before recording. Direct receiver USB remains optional.
- Four classes including REST. Default four repetitions, three seconds each, one-second settling; whole repetitions 1–2 train, 3 validation, 4 test. Augment training only.
- Keep architecture fixed (basic, deep, or temporal); optionally initialize matching four-class Keras weights. Preserve existing temporal three-class behavior outside this workflow.
- Stop before deployment on bad capture, failed validation, incompatible C++ results, build errors, ambiguous devices, or timeouts. No hardware success claim without device verification.
- Reset the selected robot to BOOTSEL before live capture to stop old driving firmware. Use SDK's 1200-baud reset and a uniquely newly mounted RP2040 drive, then verify the new model's hash over USB after flashing.
- Default firmware displays inference with motors disabled; `--drive` explicitly selects existing gesture driving. Keep raw receiver connected to UART throughout.
- Prepare caches before the demo. Offline recordings and `--no-flash` support end-to-end software verification without attached hardware.
- Preserve the other agent's uncommitted work; changes remain in this checkout without staging/committing unrelated files.

## Review focus

- Lost/reset counters, partial lines, wrong sampling rate, and buffered data must not silently produce valid trials.
- Missing REST, augmented validation/test leakage, poor per-class actions, and incompatible initial models must block export/deployment.
- Multiple serial devices or boot volumes must never select an arbitrary flash target.
- Failed or interrupted stages must retain evidence and never advance to flashing.
- Firmware identity and actual predictions must be verified after reboot; a successful copy alone is insufficient.

### Task 1: Guided capture

Files: `examples/emg_calibration/capture.py`, `test_capture.py`.
Interface: `parse_sample(bytes)`, `capture_trial(port, seconds)`, `collect(port, output, repetitions, hold, settle)` writes the existing repetition CSV contract.

- [x] Write/run failing tests for parsing, counter discontinuities, bad rate, settling exclusion, and per-repetition labels.
- [x] Implement bounded capture, prompts, CSV persistence, and quality reports.
- [x] Run capture tests and existing classifier tests.

### Task 2: Train and verify

Files: `examples/emg_classifier/train.py` (additive flags only), `examples/emg_calibration/pipeline.py`, `test_pipeline.py`, dedicated CMake include and C++ checker.
Interfaces: trainer emits existing export contract; `quality_gate(model_dir)` validates all four int8 classes and action policy; dedicated checker compares exact C++ classifier outputs with reference vectors.

- [x] Test four-class temporal export, split/augmentation separation, rejected metrics, and wrong initial model.
- [x] Add trainer flags; implement orchestration, artifact records, bounded subprocesses, and quality gate.
- [x] Run a real training/export and C++ compatibility check on existing recorded data, explicitly not a new-wearer validation.

### Task 3: Build, flash, and run

Files: `examples/emg_calibration/deploy.py`, `test_deploy.py`, `run.py`, `README.md`, `requirements.txt`, `scripts/emg-calibrate.sh`, `scripts/build-emg-calibration-container.sh`, dedicated CMake target and firmware hash report.
Interfaces: `prepare`, `run`, `ports` CLI subcommands; flash returns the verified matching serial device; run logs live predictions.

- [x] Test ambiguous devices, mount detection, UF2 validation, reboot identity, failed subprocess sequencing, and CLI validation.
- [x] Implement cache preparation, native/Docker builds, 1200-baud reset, bounded USB re-enumeration, UF2 copy, and post-flash identity check.
- [x] Verify Python suite, real host/ARM builds, offline complete workflow, and documentation commands.
- [x] Request independent final review and fix material findings with regression tests.

## Execution ledger

- Baseline: classifier suite 22 tests passed. No physical USB devices attached. Existing Docker image available via desktop-linux.
- Workspace decision: build in place to retain the ongoing augmentation and driving changes on which this framework depends; no git changes outside feature files.
- Tasks 1–3 implemented. Guided capture, basic/deep/temporal four-class training, optional initial Keras weights, held-out gates, C++ checking, cached host/ARM builds, bootstrap capture firmware, USB relay, automatic reset/flash, identity verification, and live display are present.
- Independent review completed. Fixed mount identity/path reuse by correlating USB serial and retaining a directory descriptor; fixed stale capture buffers and malformed sample handling; added confirmed-action gating, verification of model bytes inside UF2, full boot/prediction checks, and ignored generated bytecode. Regression cases pass.
- User-driven design update: use robot USB capture by default; bootstrap remains motor-off, final driving requires `--drive`. No extra receiver USB data cable is required.
- Verification: original classifier tests and stream tests passed. Real basic software rehearsal completed in 306.7 s including a cold ARM build. Prepared USB capture firmware in 38.6 s with warm caches. Four-class temporal/drive software rehearsal completed in 59.6 s; 100% held-out int8 accuracy and zero REST movement on existing recordings, with confirmed movement recall ~97.8%. These measurements exclude physical acquisition/flashing and do not establish new-wearer accuracy.
- Remaining limitation: OS disk writes may outlast the nominal stage/subprocess budget if a USB mount stalls. Documented. Physical USB acquisition/reset/flash and new-wearer timing could not be exercised because no devices were attached.
- Additional regression: Docker writes cidfiles without a newline; cleanup now handles that EOF without changing a successful build's exit status, while preserving failed build statuses. Test reproduced failure and passed after the fix. Finalized-weight initialization was also exercised through real training/export.
- December 10 hardware investigation: measured ~200 accepted samples/s plus ~50 invalid records/s, with no new inference. User reports IMU may now share UART. Raw record format remains unconfirmed because the user is manually resetting/flashing the robot and requested continued work without hardware access. Do not claim the live IMU cause is confirmed or the parser fixed until a raw record or receiver source establishes the wire format.
- Fixed two automatic-deployment compatibility issues discovered during investigation: identify older firmware from a validated periodic EMG status when the startup banner is not repeated; allow ROM bootloader/app serial differences only when the newly appeared boot drive is on the same physical USB port. Regression tests cover these cases and reject different ports.
