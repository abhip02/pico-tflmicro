# Source provenance

## Myo protocol

`src/myo_protocol/myo_bluetooth.h` is copied unchanged from
[project-sparthan/sparthan-myo](https://github.com/project-sparthan/sparthan-myo)
commit `0374475d0a247a4c13a4ad3c20ad0ed7a1123cc7`,
`src/includes/myo_bluetooth.h`. The original Apache-2.0 notice is retained, with
the full license from `thalmiclabs/myo-bluetooth` alongside it. Sparthan's MIT
license is retained as `SPARTHAN_LICENSE.md`.

The new sketch implements connection/discovery/subscription using Bluefruit's
BLE client API. It does not compile Sparthan's ESP32-only `myo.cpp` or claim
upstream support for Nordic hardware.

## SparkFun board support

`board_support/variants/` and `sparkfun_boards.txt` originate in
[sparkfun/nRF52840_Breakout_MDBT50Q](https://github.com/sparkfun/nRF52840_Breakout_MDBT50Q)
commit `46f154b42a57c1eed5dd1d212e41cef3c25b264b`, `Firmware/Arduino/`.
The variant sources are unchanged and retain their LGPL-2.1-or-later notices.
Local board metadata corrections:

- Give the CircuitPython VID/PID entry its own index instead of overwriting
  the application identity; add the sketch's upstream-selected `0x5284` PID.
- Use the distinct `SPARKFUN_NRF52840_MINI` build identifier for compile guards.
- Specify the nRF52840 UF2 family ID.
- Correct available RAM to 237,568 bytes, matching core 1.7.0's S140 v6 linker
  region `0x20006000` through `0x20040000`.

The supplied installer targets Adafruit nRF52 **1.7.0**, using a supplemental
`boards.local.txt` rather than changing the package's original `boards.txt`.
The installed core supplies Bluefruit, TinyUSB, FreeRTOS and their licenses.
