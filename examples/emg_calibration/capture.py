"""Guided acquisition using the trainer's repetition CSV contract."""
import csv
import json
from pathlib import Path
import re
import time

LABELS = ('FIST', 'WRIST_EXTENSION', 'WRIST_FLEXION', 'REST')
PROMPTS = {
    'REST': 'Relax your hand and wrist completely',
    'FIST': 'Make a comfortable fist; keep your wrist neutral',
    'WRIST_EXTENSION': 'Bend your wrist backward, toward the back of your forearm',
    'WRIST_FLEXION': 'Bend your wrist forward, toward the palm side of your forearm',
}
FIELDS = ['Timestamp', *[f'Channel_{i}' for i in range(1, 9)], 'movement', 'rep', 'sample']


def parse_sample(line):
    if line.startswith(b'raw,'):
        line = line[4:]
    if not line.endswith(b'\n') or len(line) > 256:
        raise ValueError('Incomplete or oversized EMG line')
    try:
        values = [int(x) for x in re.split(r'[,\s]+', line.decode('ascii').strip())]
    except (UnicodeError, ValueError) as error:
        raise ValueError('Expected eight integer channels, optionally preceded by a counter') from error
    counter = values.pop(0) if len(values) == 9 else None
    if len(values) != 8 or any(v < -128 or v > 127 for v in values):
        raise ValueError('Expected eight RAW channels in [-128, 127]')
    if counter is not None and not 0 <= counter <= 0xffffffff:
        raise ValueError('Counter must be an unsigned 32-bit integer')
    return counter, values


def capture_trial(port, seconds, *, clock=time.monotonic):
    """Collect a bounded trial, rejecting gaps instead of inventing samples."""
    if seconds < 1:
        raise ValueError('Hold each state for at least one second')
    started = clock()
    rows, previous, has_counter = [], None, None
    ignored = 0
    while clock() - started < seconds:
        line = port.readline(256)
        now = clock()
        if not line:
            if now - (rows[-1][0] if rows else started) > 0.25:
                raise ValueError('EMG stream stopped for over 250 ms; check receiver/pairing')
            continue
        try:
            counter, values = parse_sample(line)
        except ValueError:
            # Receiver status messages are allowed; corrupt numeric samples are not.
            if not line.startswith((b'status,', b'event,', b'emg_stream_v2,', b'prediction_header,',
                                    b'model_sha256,', b'model_variant,', b'calibration_protocol,',
                                    b'calibration,', b'drive_mode,')):
                raise
            ignored += 1
            continue
        if has_counter is not None and has_counter != (counter is not None):
            raise ValueError('EMG counter format changed during a trial')
        has_counter = counter is not None
        if previous is not None and counter != (previous + 1) & 0xffffffff:
            raise ValueError('Lost, repeated, or reset sample counter; repeat calibration')
        if rows and now - rows[-1][0] > 0.1:
            raise ValueError('EMG pause exceeded 100 ms; repeat calibration')
        previous = counter
        rows.append((now, values, len(rows)))
    if len(rows) < 2 or rows[-1][0] <= rows[0][0]:
        raise ValueError('No usable EMG samples')
    rate = (len(rows) - 1) / (rows[-1][0] - rows[0][0])
    if not 160 <= rate <= 240 or len(rows) < 160 * seconds:
        raise ValueError(f'Expected RAW 200 Hz; received {rate:.1f} Hz / {len(rows)} samples')
    return rows, {'samples': len(rows), 'sample_rate_hz': rate,
                  'counter_present': bool(has_counter), 'ignored_status_lines': ignored}


def collect(port, output, repetitions=4, hold=3.0, settle=1.0, *,
            clock=time.monotonic, say=lambda s: print(s, flush=True)):
    if repetitions < 4 or hold < 1 or settle < 0:
        raise ValueError('Need at least four repetitions, hold >= 1 s, settle >= 0 s')
    output = Path(output)
    output.mkdir(parents=True, exist_ok=False)
    reports = []
    port.reset_input_buffer()
    with (output / 'calibration.csv').open('x', newline='') as destination:
        writer = csv.writer(destination)
        writer.writerow(FIELDS)
        for rep in range(1, repetitions + 1):
            for label in ('REST', *LABELS[:3]):
                say(f'\nRepetition {rep}/{repetitions} — {label}: {PROMPTS[label]}')
                say(f'Get ready ({settle:g} s)...')
                until = clock() + settle
                # Continuously drain during transitions so stale samples cannot be labeled.
                while clock() < until:
                    port.readline(256)
                say(f'HOLD {label} for {hold:g} seconds...')
                # Clear bytes accumulated during prompts/disk writes, then discard
                # through the next newline to start on a complete fresh sample.
                port.reset_input_buffer()
                partial_deadline = clock() + 0.25
                while clock() < partial_deadline:
                    if port.readline(256).endswith(b'\n'):
                        break
                else:
                    raise ValueError('No complete EMG line at hold boundary')
                rows, report = capture_trial(port, hold, clock=clock)
                for timestamp, values, index in rows:
                    writer.writerow([f'{timestamp:.9f}', *values, label, rep, index])
                destination.flush()
                reports.append({'label': label, 'rep': rep, **report})
                (output / 'capture.json').write_text(json.dumps(reports, indent=2) + '\n')
                say(f'Recorded {len(rows)} samples at {report["sample_rate_hz"]:.1f} Hz. Release.')
    say('\nCalibration captured. Relax while the personalized model is trained.')
    return reports
