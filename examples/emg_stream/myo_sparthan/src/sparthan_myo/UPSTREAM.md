# Bundled Sparthan Myo source

Source: https://github.com/project-sparthan/sparthan-myo
Commit: `0374475d0a247a4c13a4ad3c20ad0ed7a1123cc7` (master when fetched).
Original library version: 0.1. License: MIT, retained in `LICENSE.md`.
`includes/myo_bluetooth.h` also retains its upstream Apache-2.0 notice.

The source lives under the sketch's `src/` so Arduino compiles it recursively;
no separate Library Manager install is required. This is a local modified copy,
not a new upstream release. Use Arduino ESP32 core **2.0.17**.

Local changes to `myo.h` / `myo.cpp`:

- Initialize `pClient` to null.
- Make `connected` and `detected` atomic because BLE callbacks and Arduino's
  loop run in different tasks.
- Remove `disconnect()` and `delete pClient` from the disconnect callback.
  Deleting the active client during its own BLE event invalidates objects still
  used by that event. The sketch restarts from Arduino task context instead.
- Check the BLE connection result and clear status when connection/service
  discovery fails.

The sketch uses Sparthan's scanning, connection, mode and sleep APIs. It
registers callbacks on all four EMG characteristics using the public `pClient`:
the upstream helper enables all four CCCDs but returns only the first
characteristic, and its example consequently handles only that characteristic.

This is a single-armband bring-up sketch. It restarts on disconnection or a
three-second EMG stall, and discovers the first advertising Myo. It does not
claim a general repair or hardware validation of the rest of this old library;
the unused info/firmware/IMU/gesture helpers retain their upstream behavior.
