# Check a partner's Bluetooth receiver through the Pololu

The passive monitor runs on the **Pololu 3pi+ 2040**. It displays whatever bytes
arrive from the dev board over UART, without requiring this project's framing
or changing the partner's Bluetooth firmware. Motors are held off and the
robot's UART TX pin is left as an input: nothing is sent to the dev board.

Path being observed:

```text
Myo --BLE--> partner's nRF52840 firmware --UART--> Pololu --USB--> Mac
```

The monitor observes the UART hop. It cannot inspect the BLE connection state
unless the partner's firmware includes that information in its UART output.

The observed partner output is **230400 baud**, with lines such as
`6788,-5,2,5,2,1,3,1,1\n`: an increasing counter followed by eight EMG channels.
The captured hex `0A` is a newline (shown as `.` in the ASCII preview), not a
decimal point. Monitor v2 accepts this nine-field format and also the originally
described eight-field, space-terminated format. Only the eight channel values
are decoded as signed integers in -128..127; the optional counter is uint32.

## Run

1. Check **dev board TX -> Pololu GP29 (RX)** and shared GND. The optional
   reverse wire is dev board RX -> Pololu GP28. GP29 is the robot's UART0 RX
   pin; [Pololu's UART documentation](https://www.pololu.com/docs/0J86/6.10).
2. Connect the robot to the Mac with a USB data cable. Hold B, tap RESET and
   release B to expose the `RPI-RP2` drive.
3. Copy `build/firmware/uart_monitor.uf2` onto that drive. This replaces the
   robot's application temporarily; it does not modify the SparkFun board.
4. After the robot reboots, run:

   ```bash
   ls /dev/cu.usbmodem*
   screen /dev/cu.usbmodemXXXX 230400
   ```

   Substitute the actual device name. Exit `screen` with Ctrl-A, then K, then Y.
   The opening banner should say `uart_monitor_v2 RX=GP29 TX=disabled`.

Default **hardware UART** settings are 230400 baud, 8N1, no flow control.
These must match the partner's firmware. In the open terminal, type
`baud 115200` followed by Enter to change the UART rate, or `baud 230400` to
restore it. Commands might not echo while typing; the response confirms the
change. `clear` resets counters; `help` repeats the settings. USB terminal baud
does not change the hardware UART baud. These commands are handled by the robot
and never forwarded to the SparkFun board.

## Read the result

Once per second the monitor shows total bytes, current bytes/second, UART errors,
queue drops, and a bounded hex/ASCII preview of up to 128 good bytes from that
interval. Remaining bytes are counted and parsed, but omitted from the preview.
`csv_samples` counts complete eight-channel samples, `samples/s` shows their
rate, and `latest_csv` shows all eight channels plus the age of that sample
and the counter when supplied. An optional leading counter is excluded from
the channel array.
For the expected RAW stream, look for about 200 samples/s and a low sample age.
`csv_invalid` counts whitespace-terminated chunks that do not match this format;
startup/debug words may increment it. Embedded spaces between channel values,
columns beyond the optional counter, floats or out-of-range channel values are
not accepted by this decoder. The nine-field lines in the first hardware
capture were rejected by monitor v1; that was a format mismatch, not evidence
of bad EMG or a failing UART link.

| Observation | What it establishes / next check |
| --- | --- |
| `bytes_total` stays 0 | No UART bytes observed on GP29. Check partner's UART output enabled, TX/RX crossing, actual robot pin, power, and common ground. It does not establish whether BLE is connected. |
| `bytes_total` increases, readable numbers/text | UART traffic is reaching the robot. Compare the text with the partner's format. |
| `csv_samples` increases at about 200/s, recent `latest_csv` changes with muscle activity | Eight-channel samples are being forwarded in the expected format. Check the Myo disconnect behavior to confirm freshness/source. |
| Bytes increase but `csv_samples` stays 0 | Inspect ASCII preview for different framing/columns, noninteger values or incorrect baud. |
| Bytes increase, ASCII looks like dots/noise | May be valid binary. Inspect hex and the partner's specification before assuming corruption. |
| `uart_errors` increases | Check baud/framing, wiring, signal level or noise. Some wrong baud rates can still decode without reported errors. |
| `queue_drops` increases | The monitor could not retain all received bytes. The preview is incomplete. |
| `protocol_samples` increases | The data also passes this repository's version-1 36-byte packet validation. This field stays zero for unrelated valid formats. |

For your partner's ASCII stream, **zero `protocol_packets`/`protocol_samples`
is expected**. Use the `csv_samples` and `samples/s` fields for this test.

To establish that data is from the Myo: inspect the eight channels using the
partner's format while relaxing and flexing, and then cause a known Myo
disconnect. Confirm that the dev board stops sample output or reports the
disconnect rather than replaying old values. Reconnect and verify fresh samples
resume. Random bytes or a changing counter alone do not prove live Myo EMG.

RAW payload alone is 1600 bytes/second at 200 Hz x 8 channels. This project's
two-sample framing produces about 3600 bytes/second. CSV or another framing
scheme has its own rate; neither rate is a universal pass/fail criterion.

The partner's observed counter-plus-eight-channel ASCII format is now integrated
with the model. Flash **`emg_stream_ascii.uf2`** for classification at 230400 baud
and follow the [live inference/logger guide](LIVE_INFERENCE.md). The passive
monitor itself does no classification. `emg_stream.uf2` is the separate binary
protocol build and will not decode the partner's text stream.

## Rebuild

```bash
./scripts/build-uart-monitor-container.sh
```

Requires Docker Desktop. Use `DOCKER_CONTEXT=desktop-linux` if needed on this Mac.
Only the UART monitor and Pico SDK are compiled; TensorFlow kernels are not
needed for this target. Building does not flash either board.
