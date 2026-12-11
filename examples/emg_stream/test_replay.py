"""Cross-language protocol and model check; uses only Python's standard library."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import replay

EXECUTABLE = sys.argv.pop(1)
ROOT = Path(__file__).resolve().parent


class InteropTest(unittest.TestCase):
    def run_host(self, data):
        result = subprocess.run([EXECUTABLE, "-"], input=data, capture_output=True, check=True)
        return list(csv.DictReader(result.stdout.decode().splitlines()))

    def test_python_packets_match_desktop_reference_scores(self):
        with (ROOT / "model/verification.csv").open() as source:
            reader = csv.reader(source)
            header = next(reader)
            labels = [field.removeprefix("score_") for field in header[320:]]
            rows = [[int(v) for v in row] for row in reader]
        runs = [[row[i:i + 8] for i in range(0, 320, 8)] for row in rows]
        encoded = b"".join(packet for packet, _ in replay.packets(runs, first_stream_id=123))
        predictions = self.run_host(encoded)
        self.assertEqual(len(predictions), len(rows))
        for row, prediction in zip(rows, predictions):
            scores = row[320:]
            self.assertEqual(prediction["label"], labels[max(range(len(scores)), key=scores.__getitem__)])
            self.assertAlmostEqual(float(prediction["confidence"]), (max(scores) + 128) / 256, delta=2 / 256 + 0.0001)

    def test_csv_boundaries_and_cadence(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "test.csv"
            with path.open("w", newline="") as dest:
                writer = csv.writer(dest)
                writer.writerow(["rep", "sample"] + [f"Channel_{c}" for c in range(1, 9)])
                for rep in (1, 2):
                    for s in range(100):
                        writer.writerow([rep, s] + [s % 40 - 20] * 8)
            runs = replay.read_runs(path)
            self.assertEqual([len(r) for r in runs], [100, 100])
            output = self.run_host(b"".join(p for p, _ in replay.packets(runs, 99)))
            self.assertEqual(len(output), 14)  # Seven 40/10 windows per 100 samples.
            self.assertEqual([int(p["last_sample"]) for p in output], list(range(39, 100, 10)) * 2)
            self.assertEqual(len(replay.read_runs(path, 2)), 1)

    def test_reject_unsigned_raw_and_bad_shapes(self):
        for sample in ([128] * 8, [-129] * 8, [0] * 7):
            with self.assertRaises(ValueError):
                replay.encode([sample], 1, 0, 0)


unittest.main()
