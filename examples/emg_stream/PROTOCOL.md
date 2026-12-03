# ESP32 to robot EMG protocol, version 1

UART: **115200, 8N1, 3.3 V logic**, no flow control. ESP32 TX GPIO17 goes to
robot RX GP29; share GND. No text or line endings on this channel. Robot logs
use its separate USB connection. No UART acknowledgements are required.

Every packet is exactly **36 bytes**, encoded explicitly in little-endian
order. Use [the shared C++ codec](esp32_sender/emg_protocol.h) or
[the Python encoder](replay.py); never transmit a native C struct.

| Byte offset | Size | Field |
| --- | --- | --- |
| 0 | 2 | Sync: `A5 5A` |
| 2 | 1 | Protocol version: `01` |
| 3 | 1 | Acquisition mode: `03` (Myo unfiltered RAW) |
| 4 | 1 | Type: `01` DATA, `02` RESET, `03` DISCONNECT |
| 5 | 1 | Sample count: 1 or 2 for DATA, 0 for control packets |
| 6 | 4 | Stream/session ID, new value on every acquisition restart |
| 10 | 4 | First sample sequence number, modulo 2^32 |
| 14 | 4 | ESP32 callback receipt timestamp in microseconds, modulo 2^32 |
| 18 | 8 | First sample, channels 0 through 7, signed int8 |
| 26 | 8 | Second sample, or zero padding when count=1 |
| 34 | 2 | CRC-16/CCITT-FALSE, little-endian |

CRC covers bytes **2 through 33**, excluding sync and CRC. Parameters:
polynomial `0x1021`, initial value `0xFFFF`, no reflection, xorout `0`.
The standard check value for ASCII `123456789` is `0x29B1`.

The two sample blocks preserve the Myo's order and all eight channels. Negative
readings use their two's-complement byte representation. Clear unused payload
bytes in control or single-sample packets. The decoder ignores padding bytes.

## Session and loss handling

- Send RESET with count=0 and sequence=0 on connection/restart. Generate a new
  stream ID even if the ESP32 itself did not reboot. If RESET is lost, the new
  ID in DATA still forces a fresh window.
- Start DATA sequence at 0. Increment by the number of samples received from
  Myo, including samples dropped by a full ESP32 queue. Do not increment only
  after successfully transmitting: that would hide loss.
- Send DISCONNECT with count=0 immediately on disconnection. If this packet is
  lost, the robot's stale timeout still clears the stream.
- Keep sample/notification callbacks in acquisition order. Do not resend old
  frames; UART has no retransmission layer here. Duplicate or backward sequences
  clear the window and are discarded; a forward gap starts a fresh window.
- Timestamp each notification when the ESP32 receives it, before queueing.
  It is not an armband timestamp. Both samples in a notification share this
  packet time; use sequence and the 200 Hz rate for window sizing. Callback
  timestamps may coincide. Both sequence and timestamp wrap are supported.
- Discard queued ESP32 data older than 100 ms. Do not stamp old samples with
  a fresh transmission time or replay stale backlog as live data.
- The robot detects queue overflow, CRC failure, sample-sequence gaps, changes
  of stream ID, callback/local arrival gaps over 100 ms, and stale input after
  250 ms. It cannot detect all losses before the ESP32 callback: Myo EMG payloads
  carry no sample counter. Forward any acquisition interruption your BLE code
  detects as a disconnect/restart.

At two samples per frame this is 100 frames/s, 3600 bytes/s, or 36000 bits/s
including UART start/stop bits. No need to wait for a whole classification
window on the ESP32: forward each notification promptly.

Any changes to layout, acquisition mode or framing must update both endpoints
and the cross-language tests. Bare 16-byte Myo notifications, CSV lines and
JSON will not be accepted by this receiver without the framing above.
