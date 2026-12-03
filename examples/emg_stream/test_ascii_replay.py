"""Exercise the actual ASCII decoder, windowing, features and embedded model."""
import csv
from pathlib import Path
import subprocess
import sys
import unittest

EXECUTABLE = sys.argv.pop(1)
ROOT = Path(__file__).resolve().parent
LABELS = ["FIST", "WRIST_EXTENSION", "WRIST_FLEXION"]


def sample_line(counter, channels=None):
    channels = channels if channels is not None else [-5, 2, 5, 2, 1, 3, 1, 1]
    values = channels if counter is None else [counter, *channels]
    return ",".join(map(str, values)) + "\n"


class AsciiReplayTest(unittest.TestCase):
    def run_host(self, text):
        result = subprocess.run([EXECUTABLE, "--ascii", "-"], input=text,
                                text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        return list(csv.DictReader(result.stdout.splitlines())), result.stderr

    def test_partner_counter_is_not_a_channel_and_cadence_is_40_then_10(self):
        rows, status = self.run_host("".join(sample_line(i) for i in range(6788, 6888)))
        self.assertEqual([int(r["last_sample"]) for r in rows],
                         [6827, 6837, 6847, 6857, 6867, 6877, 6887])
        self.assertIn("samples=100", status)
        self.assertIn("invalid=0", status)

    def test_gap_restart_duplicate_and_invalid_line_require_a_new_window(self):
        for disruption, start, end, expected in [(sample_line(100), 101, 140, 139),
                                                 (sample_line(0), 1, 40, 39),
                                                 (sample_line(38), 39, 78, 78),
                                                 ("39,1,2,bad\n", 40, 79, 79)]:
            with self.subTest(disruption=disruption):
                text = "".join(sample_line(i) for i in range(39)) + disruption
                text += "".join(sample_line(i) for i in range(start, end + 1))
                rows, _ = self.run_host(text)
                self.assertEqual([int(r["last_sample"]) for r in rows], [expected])

    def test_counterless_whitespace_stream_still_runs(self):
        rows, _ = self.run_host((sample_line(None).strip() + " ") * 50)
        self.assertEqual([int(r["last_sample"]) for r in rows], [39, 49])

    def test_all_reference_windows_match_all_three_int8_scores(self):
        with (ROOT / "model/verification.csv").open() as source:
            reader = csv.reader(source)
            next(reader)
            reference = [[int(v) for v in row] for row in reader]
        text = "".join(sample_line(1000 + s, row[s * 8:s * 8 + 8])
                       for row in reference for s in range(40))
        rows, _ = self.run_host(text)
        self.assertEqual(len(rows), len(reference))
        for expected, actual in zip(reference, rows):
            scores = expected[320:]
            self.assertEqual(actual["label"], LABELS[max(range(3), key=scores.__getitem__)])
            for label, score in zip(LABELS, scores):
                self.assertAlmostEqual(int(actual["score_" + label]), score, delta=2)


unittest.main()
