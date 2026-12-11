# Gesture driving implementation plan

**Goal:** Drive the 3pi from FIST (straight), WRIST_FLEXION (left), and
WRIST_EXTENSION (right), using the motor style in `labs/my-3pi`.

**Design:** Reuse the classifier's three-consecutive-action filter, holding
the confirmed movement while another movement is pending. NO_ACTION clears
immediately. Use the lab's signed 0.1 motor power, 12-bit PWM on GP14/GP15,
and direction pins GP10/GP11; turns pivot in place. These speed and turn choices
are implementation defaults. Add `emg_drive_ascii` and `emg_drive_ascii_deep`
targets for the working 230400-baud input; existing diagnostic targets stay off.

**Approach:** Consecutive confirmations match the requested simple rule and
reuse existing code. Majority voting would need a history buffer and could
accept alternating predictions. Stopping on every candidate change would
preserve the present filter but cause unwanted stop/start motion.

**Constraints:** Preserve current uncommitted inference/model work. Stop at
startup, REST/rejected predictions, stream reset/loss/staleness, or inference
failure/expiry. Keep prediction CSV compatible. Do not flash hardware.

1. [x] Extend the stability regression for pending turns, interrupted streaks,
   immediate stops, resets and long runs; observe failure, then update filter.
2. [x] Add simple mode-to-wheel mapping and Pico motor output, with host tests
   for mapping through the actual model action names and confirmation filter.
3. [x] Wire fresh stable predictions and all stream failure paths to motors;
   add explicit driving targets, build-script outputs and mode diagnostics.
4. [x] Update usage/tuning docs and logger wording, run the host suite,
   cross-compile all EMG firmware, and review the final change.

Review focus: reversed turns; a stale mode surviving a reset; a diagnostic
target enabling motors; changed model action ordering; misleading logger text.

Baseline: all eight EMG host tests pass before this change.

Validation so far: all 12 host CTests pass. A GPIO/PWM shim exercising the
actual `drive.cpp` confirms diagnostic disablement, stopped initialization,
left/right direction pins, 409/4095 duty and zero duty on stop. This is host
verification, not a physical robot measurement. Independent code review found
no blocking issues; its redundant PWM-write/comment finding was removed.

Final validation: all six ARM firmware targets built successfully, and their
UF2/ELF artifacts were copied to `build/firmware`. Build transcript:
`build/emg-drive-build.log`. Firmware was not flashed or tested on hardware.
