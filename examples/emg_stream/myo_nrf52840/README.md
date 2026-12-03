# Myo receiver for SparkFun Pro nRF52840 Mini

Open **[myo_nrf52840.ino](myo_nrf52840.ino)** in Arduino IDE. This is the port
for the SparkFun Pro nRF52840 Mini (DEV-15025), using the Adafruit nRF52 core's
Bluefruit BLE central APIs. The Myo command and sample definitions come from
the requested `project-sparthan/sparthan-myo` repository. Its ESP32 connection
implementation is replaced here; the ESP32 sketch remains in `../myo_sparthan/`.

```text
Myo -- Bluetooth LE --> SparkFun nRF52840 Mini -- Micro-USB --> Serial Monitor
```

## Ready on this Mac

- Adafruit nRF52 board package **1.7.0** installed.
- SparkFun's board variant installed with the supplied board metadata corrections.
- Official Adafruit Boards Manager URL added to Arduino's configuration.
- Compile passed for **SparkFun Pro nRF52840 Mini / S140 6.1.1**:
  103,408 bytes of application flash (12%), 16,920 bytes of static RAM (7%).
- The board has not been uploaded or tested with Myo yet.

## When you connect the board

1. Connect the SparkFun board using a **Micro-USB data cable**, and set its power
   switch to ON. This board has native USB; the ESP32's USB bridge is not involved.
2. Restart Arduino IDE if the newly installed board is absent from the menu.
   Open this sketch and select **Tools → Board → Adafruit nRF52 Boards →
   SparkFun Pro nRF52840 Mini**.
3. Select **SoftDevice: S140 6.1.1** (the menu may show `s140 6.1.1 r0`) and
   **Debug Level: Level 0 (Release)**. Leave other settings at their defaults.
4. Select the board's `/dev/cu.usbmodem…` port. If no application port appears,
   quickly press RESET twice to enter the USB bootloader, then select the new
   port. A bootloader drive may also appear in Finder.
5. Click **Verify**, then **Upload**. Open **Serial Monitor at 115200 baud** and
   tap RESET once to see startup diagnostics.
6. Charge and wake the Myo, keep it nearby, and close Myo Connect/pyomyo or other
   clients using it. Unplug the Myo USB Bluetooth dongle for this direct test.

SparkFun documents **S140 6.1.1** as the factory SoftDevice. If this board has
previously had its bootloader or SoftDevice replaced, check its bootloader
`INFO_UF2.TXT` (if present) before uploading. A different SoftDevice requires a
matching build. This setup does not replace the bootloader or SoftDevice; use
the ordinary Upload action. A SoftDevice mismatch error is a reason to inspect
the existing firmware, not to bypass the check.

References: [SparkFun hardware/bootloader guide](https://learn.sparkfun.com/tutorials/sparkfun-pro-nrf52840-mini-hookup-guide),
[SparkFun Arduino setup](https://learn.sparkfun.com/tutorials/nrf52840-development-with-arduino-and-circuitpython/arduino-installation),
[Adafruit bootloader entry](https://github.com/adafruit/Adafruit_nRF52_Bootloader#how-to-use).

## What to expect

The sketch scans for Myo's service UUID, connects to the first matching armband,
discovers the command and EMG services, subscribes to all four EMG
characteristics, and requests **RAW/unfiltered mode 0x03** with IMU and built-in
classification disabled. No MAC address or Mac Bluetooth pairing is required.

A healthy stream should look approximately like this **illustrative** output:

```text
samples/s=200.0 packets=[25,25,25,25] bad=0 dropped=0
latest: -2  1  0  -3  2  0  1  -1
```

Each of the four BLE characteristics carries 16-byte notifications, with two
successive eight-channel signed samples per notification. The total should be
about 100 notifications / 200 samples per second. `packets` contains counts
since the last report; all four should be active. `bad` and `dropped` are
cumulative since boot. `samples/s` counts valid BLE samples received, including
any later dropped by the queue. A zero drop count verifies this local queue,
not loss-free radio delivery.

Normal mode receives all samples but prints only the latest one plus diagnostics
once per second. Set `kPlotterOnly = true`, upload again, and open **Serial Plotter**
to print both samples from every queued notification as eight tab-separated
signed readings. Check rates and drop counts in normal mode first. Flexing and
relaxing the forearm should change the readings; that still needs a physical test.

Notifications copy into a queue without serial printing or waiting. The sketch
rescans after disconnection and reconnects after a three-second EMG stall. It
uses one Myo at a time. It is a bench acquisition sketch, not robot firmware:
it sends no UART robot packets and does not drive motors. The existing ESP32
UART adapter needs an nRF52840-specific transport port before use here.

## Reproduce the setup

In Boards Manager, install **Adafruit nRF52 by Adafruit, version 1.7.0**, using:

```text
https://adafruit.github.io/arduino-board-index/package_adafruit_index.json
```

Then, from the repository root on macOS, install the supplied SparkFun variant:

```bash
python3 examples/emg_stream/myo_nrf52840/board_support/install.py \
  --core "$HOME/Library/Arduino15/packages/adafruit/hardware/nrf52/1.7.0"
```

The installer adds `boards.local.txt` and `variants/sparkfun_nrf52840_mini/`.
It preserves unrelated board definitions and refuses to replace a differing
SparkFun variant. A board-package reinstall/update may require reinstalling
this variant. No extra Myo or ArduinoBLE library is needed; Bluefruit and TinyUSB
are included in the Adafruit core.

The verified compile command is:

```bash
env LC_ALL=en_US.UTF-8 LANG=en_US.UTF-8 \
  "/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli" \
  compile --fqbn adafruit:nrf52:sparkfunnrf52840mini:softdevice=s140v6 \
  --build-path build/arduino-myo-nrf52840 \
  --config-file "$HOME/.arduinoIDE/arduino-cli.yaml" \
  examples/emg_stream/myo_nrf52840
```

The explicit locale avoids an error in Adafruit's bundled `nrfutil` when a
terminal exports `C.UTF-8`, which macOS does not provide. The command produces
an application HEX and serial-DFU ZIP under `build/arduino-myo-nrf52840/`.
Compilation verifies the board-specific API/build path; BLE acquisition,
USB uploading, signal response and reconnect behavior remain hardware checks.
