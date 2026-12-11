import csv
import io
from pathlib import Path
import tempfile
import unittest

from capture import parse_sample, capture_trial, collect


class Clock:
    def __init__(self):
        self.now = 0.0
    def __call__(self):
        return self.now


class Stream:
    def __init__(self, clock, hz=200, gap=False):
        self.clock, self.hz, self.gap = clock, hz, gap
        self.counter = 0
    def reset_input_buffer(self):
        pass
    def readline(self, size=256):
        self.clock.now += 1 / self.hz
        self.counter += 2 if self.gap else 1
        return (','.join(map(str, [self.counter] + [self.counter % 30] * 8)) + '\n').encode()


class CaptureTest(unittest.TestCase):
    def test_counter_and_channels_are_distinct(self):
        self.assertEqual(parse_sample(b'123,-128,127,0,1,2,3,4,5\r\n'),
                         (123, [-128, 127, 0, 1, 2, 3, 4, 5]))
        self.assertEqual(parse_sample(b'1\t2\t3\t4\t5\t6\t7\t8\n'),
                         (None, list(range(1, 9))))
        for line in [b'1,2\n', b'0,0,0,0,0,0,0,128\n', b'nan,1,2,3,4,5,6,7\n',
                     b'1,2,3,4,5,6,7,8', b'-1,1,2,3,4,5,6,7,8\n']:
            with self.subTest(line=line), self.assertRaises(ValueError):
                parse_sample(line)

    def test_capture_requires_live_200hz_and_continuous_counter(self):
        clock = Clock()
        rows, report = capture_trial(Stream(clock), 1, clock=clock)
        self.assertGreaterEqual(len(rows), 198)
        self.assertAlmostEqual(report['sample_rate_hz'], 200, places=4)
        for hz, gap in [(50, False), (200, True)]:
            clock = Clock()
            with self.assertRaises(ValueError):
                capture_trial(Stream(clock, hz, gap), 1, clock=clock)

    def test_malformed_counterless_samples_are_not_status_messages(self):
        for bad in [b'nan,1,2,3,4,5,6,7\n', b'  1,2,bad,4,5,6,7,8\n']:
            clock = Clock()
            stream = Stream(clock)
            normal = stream.readline
            def read(size=256):
                line = normal(size)
                return bad if stream.counter == 10 else line.split(b',', 1)[1]
            stream.readline = read
            with self.assertRaises(ValueError):
                capture_trial(stream, 1, clock=clock)

    def test_robot_forwarded_raw_lines_are_supported(self):
        self.assertEqual(parse_sample(b'raw,9,1,2,3,4,5,6,7,8\n'), (9, list(range(1, 9))))

    def test_each_hold_discards_pending_samples_after_prompt(self):
        clock = Clock()
        stream = Stream(clock)
        pending = []
        normal = stream.readline
        stream.reset_input_buffer = pending.clear
        stream.readline = lambda size=256: pending.pop(0) if pending else normal(size).split(b',', 1)[1]
        def say(message):
            if message.startswith('HOLD'):
                pending.extend([b'99,99,99,99,99,99,99,99\n'] * 10)
        with tempfile.TemporaryDirectory() as temp:
            collect(stream, Path(temp) / 'data', 4, 1, 0, clock=clock, say=say)
            with (Path(temp) / 'data/calibration.csv').open() as source:
                self.assertFalse(any(row['Channel_1'] == '99' for row in csv.DictReader(source)))

    def test_collect_prompts_and_keeps_all_four_classes_and_repetitions(self):
        clock = Clock()
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / 'recordings'
            messages = []
            collect(Stream(clock), output, 4, 1, 0.1, clock=clock, say=messages.append)
            with (output / 'calibration.csv').open() as f:
                rows = list(csv.DictReader(f))
            self.assertEqual({r['movement'] for r in rows},
                             {'FIST', 'WRIST_EXTENSION', 'WRIST_FLEXION', 'REST'})
            self.assertEqual({r['rep'] for r in rows}, {'1', '2', '3', '4'})
            self.assertEqual(sum('HOLD' in m for m in messages), 16)
            self.assertGreater(float(rows[0]['Timestamp']), 0.1)
            self.assertTrue((output / 'capture.json').exists())


if __name__ == '__main__':
    unittest.main()
