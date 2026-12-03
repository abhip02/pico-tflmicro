# Myo → ESP32 with Sparthan Myo

Open **[myo_sparthan.ino](myo_sparthan.ino)** in Arduino IDE. Keep the entire
`myo_sparthan` folder together, including `src/`. It bundles the requested
[project-sparthan/sparthan-myo](https://github.com/project-sparthan/sparthan-myo)
source with small connection-handling corrections documented in
[UPSTREAM.md](src/sparthan_myo/UPSTREAM.md). No separate Myo library installation
is needed for this sketch.

The first test is:

```text
Myo armband -- Bluetooth LE --> ESP32-WROOM-32 -- USB --> Serial Monitor
```

## Arduino settings

1. Install **esp32 by Espressif Systems, version 2.0.17** in Boards Manager.
   This version was installed on this Mac during setup. If installing on another
   machine, add this URL in Arduino IDE Settings → Additional Boards Manager URLs:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`.
2. Select **Tools → Board → esp32 → ESP32 Dev Module** for the generic original
   ESP32-WROOM-32 development board. This is not the Arduino Nano ESP32 profile.
3. Use the default **4 MB flash / Default 4MB with SPIFFS** partition setting,
   PSRAM disabled, and **Upload Speed: 115200** for initial testing.
4. Connect the board with a USB data cable. Select the new serial port under
   **Tools → Port** (often `/dev/cu.usbserial-…` or `/dev/cu.SLAB_USBtoUART` on macOS).
5. Click **Verify**, then **Upload**. If uploading remains at `Connecting…`, hold
   **BOOT**, start the upload again, and release BOOT once writing starts.
6. Open **Tools → Serial Monitor**, select **115200 baud**, then tap **EN/RESET**.

Use core 2.0.17 for this copy: Espressif changed BLE string and other APIs in
3.x, while Sparthan uses the 2.x interface. The sketch checks the major version
at compile time. BLE support is already included in the ESP32 board package.
See [Espressif installation instructions](https://docs.espressif.com/projects/arduino-esp32/en/latest/installing.html)
and [BLE migration notes](https://docs.espressif.com/projects/arduino-esp32/en/latest/migration_guides/2.x_to_3.0.html#ble).

## Start receiving

- Charge the Myo, disconnect its charging cable, and move/wear it to wake it.
- Close Myo Connect, pyomyo, and other programs connected to the armband.
  Unplug its USB Bluetooth dongle for this direct ESP32 test.
- Keep the Myo close to the ESP32. The sketch scans for Myo's service UUID;
  there is no MAC address to enter or Mac Bluetooth pairing step.
- Use one nearby Myo for this test: the upstream scanner selects the first one
  it finds.

After discovery, the console reports RAW mode requested. A healthy stream should
then produce approximately this **illustrative** status once per second:

```text
samples/s=200.0 packets=[25,25,25,25] bad=0 dropped=0
latest: -2  1  0  -3  2  0  1  -1
```

The four `packets` counts correspond to the four BLE EMG characteristics during
the reporting interval. Together they should deliver about 100 notifications/s;
each notification contains **two successive samples of all eight channels**.
`samples/s` counts received valid samples, including any later dropped by the
serial queue. `bad` and `dropped` are cumulative since boot. The first interval
may be lower; all four packet counts should keep increasing thereafter.

The sketch selects **RAW/unfiltered mode 0x03**, disables IMU and built-in gesture
classification, and prevents sleep during streaming. It keeps signed values
(-128 through 127) and the original channel order. The stock EMG example uses
filtered mode 0x02 and registers a callback only for the first characteristic;
this sketch explicitly registers all four.

For a graph, change `kPlotterOnly` near the top of the sketch to `true`, upload
again, and open **Serial Plotter at 115200 baud**. It prints both samples from
every queued notification, eight tab-separated signed readings per line. In
normal monitor mode it receives all samples but prints only the latest sample
once per second, alongside rate diagnostics. Use monitor mode first to check
that all four characteristics work and the queue is not dropping packets.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| No serial port | Use a data-capable cable and try another USB port/hub. Check the board's actual USB bridge (CP210x/CH340/etc.) before installing its manufacturer's driver. |
| Garbled console | Select 115200 baud and reset the ESP32. |
| Repeated scanning | Wake/charge Myo, move it closer, and close other BLE clients. |
| Connected but no valid EMG | Check the error preceding the automatic restart; the sketch checks services, characteristics, and descriptors. |
| One packet counter stays zero | Subscription/streaming is incomplete; retain all four registrations and capture the console output for diagnosis. |
| Build error involving `String`/`std::string` | Select ESP32 core 2.0.17. |
| Disconnect or three-second stream stall | This bring-up sketch restarts the ESP32 and scans again. |

This sketch tests **Myo → ESP32** only. It does not transmit robot packets or
drive motors. Once acquisition is confirmed, the existing
[UART sender adapter](../esp32_sender/README.md) is the next integration step;
it needs every original 16-byte notification, with connection/disconnection
events and frequent polling. Serial Plotter text is not the robot protocol.

## Verification

Compile **passed** for `esp32:esp32:esp32`, Arduino ESP32 core 2.0.17:
1,121,185 bytes of program storage (85% of the default app partition), 40,196
bytes of static RAM (12%). Hardware streaming has not yet been verified.
The native build command on this Mac is:

```bash
"/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli" \
  compile --fqbn esp32:esp32:esp32 \
  --build-path build/arduino-myo-sparthan \
  --config-file "$HOME/.arduinoIDE/arduino-cli.yaml" \
  examples/emg_stream/myo_sparthan
```

Compilation is separate from physical validation. Confirm connection, all four
packet counters, roughly 200 samples/s, zero malformed/queue-dropped packets,
signal changes on muscle contraction, and disconnect/recovery on the hardware.
