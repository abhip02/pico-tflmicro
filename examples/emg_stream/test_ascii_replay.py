"""Exercise the actual ASCII decoder, windowing, features and embedded model."""
import csv
from pathlib import Path
import subprocess
import sys
import unittest

EXECUTABLE = sys.argv.pop(1)
ROOT = Path(__file__).resolve().parent
REFERENCE = Path(sys.argv.pop(1)) if len(sys.argv) > 1 else ROOT / "model/verification.csv"
with REFERENCE.open() as source:
    HEADER = next(csv.reader(source))
SAMPLE_FIELDS = next(i for i, name in enumerate(HEADER) if name.startswith("score_"))
WINDOW = SAMPLE_FIELDS // 8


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

    def test_partner_counter_is_not_a_channel_and_cadence_matches_model(self):
        rows, status = self.run_host("".join(sample_line(i) for i in range(6788, 6888)))
        self.assertEqual([int(r["last_sample"]) for r in rows],
                         list(range(6788 + WINDOW - 1, 6888, 10)))
        self.assertIn("samples=100", status)
        self.assertIn("invalid=0", status)

    def test_gap_restart_duplicate_and_invalid_line_require_a_new_window(self):
        for disruption, start, expected in [
                (sample_line(100), 101, 100 + WINDOW - 1),
                (sample_line(0), 1, WINDOW - 1),
                (sample_line(WINDOW - 2), WINDOW - 1, 2 * WINDOW - 2),
                (f"{WINDOW - 1},1,2,bad\n", WINDOW, 2 * WINDOW - 1)]:
            with self.subTest(disruption=disruption):
                text = "".join(sample_line(i) for i in range(WINDOW - 1)) + disruption
                text += "".join(sample_line(i) for i in range(start, start + WINDOW))
                rows, _ = self.run_host(text)
                self.assertEqual([int(r["last_sample"]) for r in rows], [expected])

    def test_counterless_whitespace_stream_still_runs(self):
        rows, _ = self.run_host((sample_line(None).strip() + " ") * (WINDOW + 10))
        self.assertEqual([int(r["last_sample"]) for r in rows], [WINDOW - 1, WINDOW + 9])

    def test_all_reference_windows_match_int8_scores_and_rest_is_no_action(self):
        with REFERENCE.open() as source:
            reader = csv.reader(source)
            header = next(reader)
            labels = [field.removeprefix("score_") for field in header[SAMPLE_FIELDS:]]
            reference = [[int(v) for v in row] for row in reader]
        text = "".join(sample_line(1000 + s, row[s * 8:s * 8 + 8])
                       for row in reference for s in range(WINDOW))
        rows, _ = self.run_host(text)
        self.assertEqual(len(rows), len(reference))
        if "REST" in labels:
            self.assertIn("REST", {row["label"] for row in rows})
        for expected, actual in zip(reference, rows):
            scores = expected[SAMPLE_FIELDS:]
            self.assertEqual(actual["label"], labels[max(range(len(scores)), key=scores.__getitem__)])
            if actual["label"] == "REST":
                self.assertEqual(actual["action"], "NO_ACTION")
                self.assertEqual(actual["stable_action"], "NO_ACTION")
            for label, score in zip(labels, scores):
                self.assertAlmostEqual(int(actual["score_" + label]), score, delta=2)


unittest.main()
