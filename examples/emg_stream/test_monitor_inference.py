"""CLI regression: real console input must produce useful saved predictions."""
import csv
import importlib.util
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parent
HEADER = ("prediction_header,number,uptime_ms,last_sample,label,confidence,activity,"
          "action,stable_action,inference_us,p_FIST,p_WRIST_EXTENSION,p_WRIST_FLEXION\n")


class LoggerTest(unittest.TestCase):
    @unittest.skipUnless(os.name == "posix" and importlib.util.find_spec("serial"),
                         "optional serial integration needs pyserial and a POSIX pseudo-terminal")
    def test_real_serial_capture_preserves_fragmented_prediction(self):
        import pty
        master, slave = pty.openpty()
        process = None
        try:
            with tempfile.TemporaryDirectory() as directory:
                output = Path(directory) / "session"
                process = subprocess.Popen([sys.executable, str(ROOT / "monitor_inference.py"),
                                            "--port", os.ttyname(slave), "--duration", "1.5",
                                            "--output", str(output)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                started = b""
                deadline = time.monotonic() + 5
                while b"Listening to" not in started and time.monotonic() < deadline:
                    ready, _, _ = select.select([process.stdout], [], [], 0.1)
                    if ready:
                        chunk = os.read(process.stdout.fileno(), 4096)
                        if not chunk:
                            break
                        started += chunk
                self.assertIn(b"Listening to", started, "Serial logger never opened the port")
                os.write(master, HEADER.encode() + b"prediction,1,200,39,FIST,0.")
                time.sleep(0.05)  # Split one line across actual serial read calls.
                os.write(master, b"9375,17.2,FIST,NO_ACTION,1234,0.9375,0.0312,0.0312\n")
                stdout, stderr = process.communicate(timeout=5)
                self.assertEqual(process.returncode, 0, stderr.decode())
                with (output / "predictions.csv").open() as source:
                    rows = list(csv.DictReader(source))
                self.assertEqual(len(rows), 1)
                self.assertEqual(rows[0]["confidence"], "0.9375")
                self.assertIn(b"93.8%", stdout)
        finally:
            if process is not None and process.poll() is None:
                process.kill()
                process.communicate()
            os.close(master)
            os.close(slave)

    def test_console_events_malformed_rows_and_prediction_loss_remain_visible(self):
        fixture = ("emg_stream_v2,input=UART0_GP29,format=ASCII,model=OK\n" + HEADER +
                   "prediction,1,200,6827,FIST,0.9375,17.2,FIST,NO_ACTION,1234,0.9375,0.0312,0.0312\n"
                   "prediction,2,250,6837,FIST,nan,17.2,FIST,NO_ACTION,1250,0.9375,0.0312,0.0312\n"
                   "status,state=RUNNING,samples_s=200.0,inferences_s=20.0,invalid=0\n"
                   "prediction,3,300,6847,FIST,0.9375,17.2,FIST,FIST,1270,0.9375,0.0312,0.0312\n"
                   "event,stale,NO_ACTION\n")
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "session"
            result = subprocess.run([sys.executable, str(ROOT / "monitor_inference.py"),
                                     "--input", "-", "--output", str(output)],
                                    input=fixture, text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue((output / "predictions.csv").exists(), "Logger did not save any predictions")
            with (output / "predictions.csv").open() as source:
                rows = list(csv.DictReader(source))
            self.assertEqual([r["number"] for r in rows], ["1", "3"])
            self.assertEqual(rows[1]["stable_action"], "FIST")
            self.assertEqual(rows[1]["p_WRIST_FLEXION"], "0.0312")
            self.assertEqual((output / "console.log").read_text(), fixture)
            self.assertIn("93.8%", result.stdout)
            self.assertIn("samples_s=200.0", result.stdout)
            self.assertIn("event,stale", result.stdout)
            self.assertIn("malformed", result.stdout)
            self.assertIn("missing", result.stdout)


unittest.main()
