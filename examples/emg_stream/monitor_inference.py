"""Display and save USB inference logs from the Pololu robot."""
import argparse
import csv
from datetime import datetime
import math
import os
from pathlib import Path
import sys
import time

FIELDS = ["number", "uptime_ms", "last_sample", "label", "confidence", "activity",
          "action", "stable_action", "inference_us", "p_FIST", "p_WRIST_EXTENSION", "p_WRIST_FLEXION"]
REST_FIELDS = FIELDS + ["p_REST"]
ROBOT5_LABELS = {"STOP", "FWD", "REV", "LEFT", "RIGHT"}
ROBOT5_FIELDS = FIELDS[:9] + ["p_STOP", "p_FWD", "p_REV", "p_LEFT", "p_RIGHT"]
ALL_FIELDS = REST_FIELDS + ROBOT5_FIELDS[9:]
MOVEMENTS = {"FIST", "WRIST_EXTENSION", "WRIST_FLEXION"}


class Logger:
    def __init__(self, raw, predictions, display_every, calibration_port=None):
        self.raw = raw
        self.predictions = predictions
        self.writer = csv.DictWriter(predictions, fieldnames=["host_time", *ALL_FIELDS])
        self.writer.writeheader()
        self.predictions.flush()
        self.display_every = display_every
        self.count = self.malformed = self.missing = 0
        self.last_number = None
        self.pending = b""
        self.discarding = False
        self.calibration_port = calibration_port
        self.calibrating = calibration_port is not None

    def feed(self, data):
        self.raw.write(data)
        self.raw.flush()
        self.pending += data
        while b"\n" in self.pending:
            line, self.pending = self.pending.split(b"\n", 1)
            if self.discarding:
                self.discarding = False
                continue
            self.line(line.decode("utf-8", errors="replace").rstrip("\r"))
        if len(self.pending) > 8192:
            print("WARNING: oversized console line; saved in console.log", flush=True)
            self.pending = b""
            self.discarding = True

    def line(self, line):
        if not line:
            return
        if self.calibration_port is not None:
            if line.startswith("emg_robot5_v1,") and "model=FAILED" in line.split(","):
                raise ValueError("Robot5 model failed to initialize")
            # The banner may already have scrolled by when the port opens.
            robot5 = line.startswith("emg_robot5_v1,") or (
                line.startswith("status,") and ",calibration_state=" in line
                and ",ignored_frames=" in line and "state=MODEL_FAILED," not in line
            )
            if robot5:
                self.calibration_port.write(b"s")
                self.calibration_port = None
                print("Calibration requested. Hold the gesture in each prompt, then type a + Enter.", flush=True)
        if self.calibrating and line == "event,calibration_complete,STOP":
            self.calibrating = False
            print("Calibration complete. Live predictions now use the calibrated model.", flush=True)
        if line.startswith("prediction_header,"):
            if line.split(",")[1:] not in (FIELDS, REST_FIELDS, ROBOT5_FIELDS):
                print("WARNING: unexpected firmware log header", flush=True)
            return
        if not line.startswith("prediction,"):
            print(line, flush=True)
            return
        try:
            values = next(csv.reader([line]))[1:]
            schemas = {len(fields): fields for fields in (FIELDS, REST_FIELDS, ROBOT5_FIELDS)}
            if len(values) not in schemas:
                raise ValueError("incomplete row")
            row = dict(zip(schemas[len(values)], values))
            for field in ("number", "uptime_ms", "last_sample", "inference_us"):
                if not 0 <= int(row[field]) <= 0xffffffff:
                    raise ValueError(field)
            for field in ("confidence", "activity", *(key for key in row if key.startswith("p_"))):
                value = float(row[field])
                if not math.isfinite(value) or value < 0 or (field != "activity" and value > 1):
                    raise ValueError(field)
            robot5 = "p_STOP" in row
            labels = ROBOT5_LABELS if robot5 else MOVEMENTS | ({"REST"} if "p_REST" in row else set())
            actions = ROBOT5_LABELS if robot5 else MOVEMENTS | {"NO_ACTION"}
            if row["label"] not in labels or any(row[f] not in actions
                                                for f in ("action", "stable_action")):
                raise ValueError("unknown label")
        except (ValueError, csv.Error):
            self.malformed += 1
            print("WARNING: malformed prediction skipped; original saved in console.log", flush=True)
            return
        number = int(row["number"])
        if self.last_number is not None:
            if number > self.last_number + 1:
                lost = number - self.last_number - 1
                self.missing += lost
                print(f"WARNING: {lost} prediction log(s) missing since #{self.last_number}", flush=True)
            elif number <= self.last_number:
                print("NOTICE: prediction counter restarted or repeated", flush=True)
        self.last_number = number
        self.count += 1
        self.writer.writerow({"host_time": datetime.now().astimezone().isoformat(timespec="milliseconds"), **row})
        self.predictions.flush()
        if not self.calibrating and (self.count == 1 or self.count % self.display_every == 0):
            scores = "  " + " ".join(f"{key[2:]}={float(row[key]):.1%}" for key in ROBOT5_FIELDS[9:]) if robot5 else ""
            activity = f"{'rms' if robot5 else 'activity'}={float(row['activity']):6.2f}  "
            print(f"#{number:6d}  {row['label']:16s} {float(row['confidence']):6.1%}  "
                  f"{activity}stable={row['stable_action']:16s}  "
                  f"infer={int(row['inference_us']) / 1000:6.2f} ms  sample={row['last_sample']}{scores}", flush=True)


def serial_module():
    try:
        import serial
        return serial
    except ImportError:
        raise SystemExit("pyserial is required for USB capture. Run: "
                         "build/emg-serial-venv/bin/python -m pip install pyserial==3.5")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--port", help="Robot USB port, e.g. /dev/cu.usbmodem1234")
    source.add_argument("--input", help="Replay a saved console.log; '-' reads stdin (no pyserial needed)")
    source.add_argument("--list", action="store_true", help="List serial ports and exit")
    parser.add_argument("--output", type=Path, help="New directory for console.log and predictions.csv")
    parser.add_argument("--display-every", type=int, default=4,
                        help="Display every Nth prediction; save every prediction (default: 4)")
    parser.add_argument("--duration", type=float, default=0, help="USB capture seconds; 0 runs until Ctrl-C")
    parser.add_argument("--interactive", action="store_true",
                        help="Robot5: type a + Enter to record/recalibrate, s + Enter to stop (POSIX)")
    parser.add_argument("--calibrate", action="store_true",
                        help="Stop Robot5 on connect, start calibration prompts and enable terminal controls")
    args = parser.parse_args()
    if args.display_every < 1 or not math.isfinite(args.duration) or args.duration < 0:
        parser.error("--display-every must be >= 1 and --duration must be >= 0")
    if args.list:
        serial_module()
        from serial.tools import list_ports
        ports = sorted(list_ports.comports(), key=lambda p: p.device)
        for port in ports:
            print(f"{port.device}\t{port.description}")
        if not ports:
            print("No serial ports found. Connect the robot by USB after flashing.")
        return 0
    if not args.port and not args.input:
        parser.error("choose --port DEVICE for live capture, or --list to find the robot")
    if (args.interactive or args.calibrate) and (not args.port or os.name != "posix"):
        parser.error("--interactive and --calibrate require --port and a POSIX terminal")
    port = None
    try:
        if args.port:
            serial = serial_module()
            # This is USB CDC line coding, not the robot's hardware UART setting.
            port = serial.Serial(args.port, baudrate=230400, timeout=0.2,
                                 exclusive=True if args.calibrate else None)
        source_file = None if port else (sys.stdin.buffer if args.input == "-" else open(args.input, "rb"))
        output = args.output or Path("build/emg-live") / datetime.now().strftime("%Y%m%d-%H%M%S-%f")
        output.mkdir(parents=True, exist_ok=False)
        with (output / "console.log").open("wb") as raw, (output / "predictions.csv").open("w", newline="") as predictions:
            logger = Logger(raw, predictions, args.display_every, port if args.calibrate else None)
            print(f"Saving every prediction to {output.resolve() / 'predictions.csv'}", flush=True)
            if port:
                print(f"Listening to {args.port}; Ctrl-C stops capture only. "
                      "Motor enablement is shown in the firmware startup line.", flush=True)
            started = last_data = last_notice = time.monotonic()
            stdin_open = args.interactive or args.calibrate
            command_buffer = b""
            if stdin_open:
                import select
                print("Robot5 controls: a + Enter records the prompted gesture; s + Enter stops and resets calibration.", flush=True)
            try:
                while not port or not args.duration or time.monotonic() - started < args.duration:
                    if stdin_open and select.select([sys.stdin], [], [], 0)[0]:
                        chunk = os.read(sys.stdin.fileno(), 256)
                        if not chunk:
                            stdin_open = False
                        command_buffer += chunk
                        while b"\n" in command_buffer:
                            command, command_buffer = command_buffer.split(b"\n", 1)
                            command = command.strip().lower()
                            if command in (b"a", b"s"):
                                port.write(command)
                            elif command:
                                print("Use a + Enter to record, or s + Enter to stop.", flush=True)
                        if len(command_buffer) > 256:
                            command_buffer = b""
                    data = (port.read(min(4096, max(1, port.in_waiting))) if port else
                            (source_file.read1(4096) if hasattr(source_file, "read1") else source_file.read(4096)))
                    if data:
                        last_data = time.monotonic()
                        logger.feed(data)
                    elif not port:
                        break
                    elif time.monotonic() - max(last_data, last_notice) >= 5:
                        print("WAITING: no USB logs for 5 seconds; check the robot port/firmware.", flush=True)
                        last_notice = time.monotonic()
            except KeyboardInterrupt:
                pass
            if logger.pending:
                print("NOTICE: trailing incomplete console line retained in console.log", flush=True)
            print(f"Saved {logger.count} predictions; malformed={logger.malformed}, "
                  f"missing_logs={logger.missing}. Logs: {output.resolve()}", flush=True)
        if source_file is not None and source_file is not sys.stdin.buffer:
            source_file.close()
    except (OSError, ValueError) as error:
        print(f"Capture failed: {error}", file=sys.stderr)
        return 1
    finally:
        if port is not None:
            port.close()
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
