#!/usr/bin/env python3
"""Encode RAW recordings or artificial samples; replay to a file or serial port."""
import argparse
import binascii
import csv
import math
from pathlib import Path
import secrets
import struct
import sys
import time


def encode(samples, stream_id, sequence, source_us, kind=1):
    if kind not in (1, 2, 3) or (kind == 1 and len(samples) not in (1, 2)) or (kind != 1 and samples):
        raise ValueError("data needs 1 or 2 samples; reset/disconnect need none")
    values = []
    for sample in samples:
        if len(sample) != 8 or any(not isinstance(v, int) or not -128 <= v <= 127 for v in sample):
            raise ValueError("each RAW sample must contain eight signed int8 values")
        values.extend(sample)
    payload = struct.pack("<16b", *(values + [0] * (16 - len(values))))
    body = struct.pack("<BBBBIII16s", 1, 3, kind, len(samples), stream_id & 0xffffffff,
                       sequence & 0xffffffff, source_us & 0xffffffff, payload)
    return b"\xa5\x5a" + body + struct.pack("<H", binascii.crc_hqx(body, 0xffff))


def read_runs(path, repetition=None):
    """Keep recording/trial/repetition, index-gap and timestamp-pause boundaries."""
    runs, current, previous = [], [], None
    with Path(path).open(newline="") as source:
        reader = csv.DictReader(source)
        fields = reader.fieldnames or []
        channels = [f"Channel_{i}" for i in range(1, 9)]
        if not set(channels) <= set(fields):
            channels = [f"ch{i}" for i in range(8)]
        if not set(channels) <= set(fields):
            raise ValueError("CSV needs Channel_1..Channel_8 or ch0..ch7")
        if repetition is not None and "rep" not in fields:
            raise ValueError("--rep requires a rep column")
        for line, row in enumerate(reader, 2):
            if repetition is not None and int(row["rep"]) != repetition:
                continue
            sample = [int(row[c]) for c in channels]
            encode([sample], 0, 0, 0)  # validate without narrowing
            key = tuple(row.get(c) for c in ("session_id", "trial_id", "rep", "movement", "label"))
            index = int(row.get("sample_index", row.get("sample", line - 2)))
            timestamp = float(row["Timestamp"]) if "Timestamp" in row else None
            if index < 0 or (timestamp is not None and not math.isfinite(timestamp)):
                raise ValueError(f"invalid index/timestamp on line {line}")
            boundary = previous is not None and (key != previous[0] or index != previous[1] + 1 or
                (timestamp is not None and (timestamp < previous[2] or timestamp - previous[2] > 0.1)))
            if boundary and current:
                runs.append(current); current = []
            current.append(sample); previous = (key, index, timestamp)
        if current:
            runs.append(current)
    if not runs:
        raise ValueError("no matching samples")
    return runs


def packets(runs, first_stream_id=None):
    session = secrets.randbits(32) if first_stream_id is None else first_stream_id
    for run in runs:
        yield encode([], session, 0, 0, kind=2), 0.0
        for i in range(0, len(run), 2):
            pair = run[i:i + 2]
            yield encode(pair, session, i, i * 5000), len(pair) / 200
        yield encode([], session, len(run), len(run) * 5000, kind=3), 0.0
        session = (session + 1) & 0xffffffff


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--csv", type=Path)
    source.add_argument("--synthetic-seconds", type=float, help="artificial transport data, not accuracy validation")
    destination = parser.add_mutually_exclusive_group(required=True)
    destination.add_argument("--output", type=Path, help="binary file for host replay")
    destination.add_argument("--port", help="USB_TEST firmware port or a 3.3V USB-UART adapter")
    parser.add_argument("--rep", type=int, help="select one recorded repetition")
    args = parser.parse_args()
    if args.csv:
        runs = read_runs(args.csv, args.rep)
    else:
        if not math.isfinite(args.synthetic_seconds) or not 0.2 <= args.synthetic_seconds <= 3600:
            parser.error("--synthetic-seconds must be between 0.2 and 3600")
        if args.rep is not None:
            parser.error("--rep requires --csv")
        runs = [[[int((s + c * 11) % 81) - 40 for c in range(8)]
                 for s in range(int(args.synthetic_seconds * 200))]]
    if args.output:
        with args.output.open("wb") as output:
            for packet, _ in packets(runs):
                output.write(packet)
    else:
        try:
            import serial
        except ImportError:
            parser.error("serial replay needs pyserial: python3 -m pip install pyserial")
        with serial.Serial(args.port, 115200, timeout=0, write_timeout=1) as port:
            time.sleep(0.3)
            for packet, period in packets(runs):
                start = time.monotonic()
                port.write(packet)
                # Avoid catch-up bursts after the host is paused or overloaded.
                while time.monotonic() - start < period:
                    incoming = port.read(port.in_waiting)
                    if incoming:
                        sys.stdout.buffer.write(incoming); sys.stdout.buffer.flush()
                    time.sleep(0.001)
            end = time.monotonic() + 0.5
            while time.monotonic() < end:
                incoming = port.read(port.in_waiting)
                if incoming:
                    sys.stdout.buffer.write(incoming); sys.stdout.buffer.flush()
                time.sleep(0.01)
    print(f"Sent {sum(map(len, runs))} samples in {len(runs)} separate streams", file=sys.stderr)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as error:
        sys.exit(str(error))
