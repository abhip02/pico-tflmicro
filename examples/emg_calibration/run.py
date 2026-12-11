#!/usr/bin/env python3
"""One-command wearer calibration, training, firmware deployment and inference."""
import argparse
from datetime import datetime
import fcntl
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import re
import shutil
import sys
import time

from capture import collect
from deploy import (enter_bootsel, flash_volume, ports, select_port, serial_api,
                    verify_embedded_model, wait_for_firmware)
from pipeline import quality_gate, run_command, training_command, stable_action_gate

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / 'build/emg-calibration-host'
ARM = ROOT / 'build/emg-calibration-arm'
READY = ROOT / 'build/emg-calibration-ready.json'


def save(path, data):
    temporary = path.with_suffix('.tmp')
    temporary.write_text(json.dumps(data, indent=2) + '\n')
    temporary.replace(path)


def validate_export(model):
    binary = (model / 'emg_model_int8.tflite').read_bytes()
    cpp = (model / 'emg_model_data.cpp').read_text()
    embedded = bytes(int(v, 16) for v in re.findall(r'0x([0-9a-fA-F]{2})\b', cpp))
    if not binary or binary != embedded:
        raise ValueError('C++ embedded model differs from exported TFLite bytes')
    return hashlib.sha256(binary).hexdigest()


class Workflow:
    def __init__(self, args):
        self.args = args
        self.started = time.monotonic()
        self.output = (args.output or ROOT / 'build/calibration' /
                       datetime.now().strftime('%Y%m%d-%H%M%S-%f')).resolve()
        self.output.mkdir(parents=True, exist_ok=False)
        self.report = {'status': 'running', 'stages': [], 'arguments': {
            k: str(v) if isinstance(v, Path) else v for k, v in vars(args).items()}}
        self.backend = args.backend
        self.volumes = []
        if self.backend == 'auto':
            self.backend = 'native' if shutil.which('arm-none-eabi-gcc') and os.environ.get('PICO_SDK_PATH') else 'docker'
        self.report['backend'] = self.backend
        self.persist()

    def remaining(self):
        return self.args.budget - (time.monotonic() - self.started)

    def persist(self):
        self.report['elapsed_seconds'] = time.monotonic() - self.started
        save(self.output / 'session.json', self.report)

    def stage(self, name, action):
        if self.remaining() <= 0:
            raise TimeoutError('Demo time budget exhausted')
        print(f'\n[{time.monotonic() - self.started:.0f}s] {name}', flush=True)
        entry = {'stage': name, 'status': 'running'}
        self.report['stages'].append(entry)
        self.persist()
        started = time.monotonic()
        try:
            result = action()
            entry['status'] = 'passed'
            return result
        except BaseException:
            entry['status'] = 'failed'
            raise
        finally:
            entry['seconds'] = time.monotonic() - started
            self.persist()

    def command(self, name, command, timeout=None):
        return run_command(command, self.output / f'{name}.log',
                           min(self.remaining(), timeout or self.remaining()), cwd=ROOT)

    def preflight(self):
        for module in ('numpy', 'tensorflow'):
            if importlib.util.find_spec(module) is None:
                raise RuntimeError(f'Missing {module}; run scripts/emg-calibrate.sh prepare first')
        if not shutil.which('cmake'):
            raise RuntimeError('CMake must be installed on the host')
        if self.backend == 'docker':
            if not shutil.which('docker'):
                raise RuntimeError('Docker is required, or select --backend native with an ARM toolchain')
            os.environ['DOCKER_CONTEXT'] = self.args.docker_context
            self.command('docker-check', ['docker', 'image', 'inspect', 'pico-tflmicro-dev:local'], 20)
        elif not shutil.which('arm-none-eabi-gcc') or not os.environ.get('PICO_SDK_PATH'):
            raise RuntimeError('Native builds require arm-none-eabi-gcc and PICO_SDK_PATH')

    def build(self, model):
        model_hash = validate_export(model)
        self.command('host-configure', ['cmake', '-S', ROOT, '-B', HOST,
            '-DTFLM_BUILD_HOST=ON', '-DCMAKE_BUILD_TYPE=Release',
            f'-DEMG_CALIBRATION_MODEL_DIR={model}'])
        self.command('host-build', ['cmake', '--build', HOST, '--target', 'emg_calibration_check', '--parallel', '4'])
        self.command('cpp-verification', [HOST / 'examples/emg_stream/emg_calibration_check', model / 'verification.csv'])
        firmware = self.output / 'firmware'
        firmware.mkdir(exist_ok=True)
        drive = 'ON' if self.args.drive else 'OFF'
        if self.backend == 'docker':
            self.command('firmware-build', ['bash', ROOT / 'scripts/build-emg-calibration-container.sh', model, firmware, drive])
        else:
            self.command('firmware-configure', ['cmake', '-S', ROOT, '-B', ARM, '-G', 'Ninja',
                '-DTFLM_BUILD_HOST=OFF', '-DPICO_BOARD=pololu_3pi_2040_robot', '-DCMAKE_BUILD_TYPE=Release',
                f'-DEMG_CALIBRATION_MODEL_DIR={model}', f'-DEMG_CALIBRATION_DRIVE={drive}'])
            self.command('firmware-build', ['cmake', '--build', ARM, '--target', 'emg_calibration', '--parallel', '4'])
            for extension in ('uf2', 'elf'):
                shutil.copy2(ARM / f'examples/emg_stream/emg_calibration.{extension}', firmware)
        uf2 = firmware / 'emg_calibration.uf2'
        verify_embedded_model(uf2.read_bytes(), (model / 'emg_model_int8.tflite').read_bytes())
        self.report.update(model_sha256=model_hash, firmware_sha256=hashlib.sha256(uf2.read_bytes()).hexdigest())
        return uf2, model_hash

    def prepare(self):
        self.stage('Checking build environment', self.preflight)
        model = self.output / 'bootstrap-model'
        shutil.copytree(self.args.model_dir.resolve(), model)
        uf2, model_hash = self.stage('Warming host and firmware build caches', lambda: self.build(model))
        save(READY, {'firmware': str(uf2), 'model_sha256': model_hash,
                     'firmware_sha256': hashlib.sha256(uf2.read_bytes()).hexdigest()})
        self.report['status'] = 'prepared'
        print('\nCaches prepared. No hardware was flashed.', flush=True)

    def park(self, robot):
        volume = enter_bootsel(robot, min(15, self.remaining()))
        self.volumes.append(volume)
        return volume

    def bootstrap(self, robot):
        if not READY.is_file():
            raise RuntimeError('Run scripts/emg-calibrate.sh prepare to create capture firmware before the demo')
        prepared = json.loads(READY.read_text())
        firmware = Path(prepared['firmware'])
        if hashlib.sha256(firmware.read_bytes()).hexdigest() != prepared['firmware_sha256']:
            raise ValueError('Prepared capture firmware was modified; run prepare again')
        volume = self.park(robot)
        flash_volume(firmware, volume)
        volume.close()
        robot.device = wait_for_firmware(robot, prepared['model_sha256'], self.output / 'bootstrap.log',
                                         min(30, self.remaining()), require_capture=True)

    def run(self):
        args = self.args
        self.stage('Checking build environment', self.preflight)
        robot = volume = receiver = None
        if not args.no_flash or not args.recordings:
            available = ports()
            if not args.no_flash or (not args.recordings and args.source == 'robot'):
                robot = select_port(available, 'robot', args.robot_port)
            if not args.recordings:
                receiver = robot if args.source == 'robot' else select_port(
                    available, 'emg', args.emg_port, getattr(robot, 'device', None))
                if args.source == 'receiver' and robot and receiver.device == robot.device:
                    raise ValueError('Receiver raw-data port and robot port must be different')
        if robot and not args.no_flash:
            if not args.recordings and args.source == 'robot':
                self.stage('Installing motor-off USB capture firmware', lambda: self.bootstrap(robot))
            else:
                volume = self.stage('Parking robot in USB boot mode', lambda: self.park(robot))
            self.report['robot'] = {'port': robot.device, 'serial_number': robot.serial_number,
                                    'boot_volume': str(volume.path) if volume else None}
        recordings = self.output / 'recordings'
        if args.recordings:
            def copy_recordings():
                sources = sorted(args.recordings.glob('*.csv'))
                if not sources:
                    raise ValueError('No recording CSV files found')
                recordings.mkdir()
                for source in sources:
                    shutil.copy2(source, recordings / source.name)
            self.stage('Importing existing recordings (not a new-wearer trial)', copy_recordings)
        else:
            if args.repetitions * 4 * (args.hold + args.settle) >= self.remaining():
                raise ValueError('Capture schedule exceeds the remaining demo budget')
            def capture():
                serial, _ = serial_api()
                with serial.Serial(receiver.device, args.baud, timeout=0.1) as connection:
                    if args.source == 'robot':
                        connection.write(b'CALIBRATE\n')
                        connection.flush()
                        deadline = time.monotonic() + 5
                        while time.monotonic() < deadline:
                            if connection.readline(2048).strip() == b'calibration,READY':
                                break
                        else:
                            raise RuntimeError('Robot did not enter capture mode; run prepare and allow bootstrap flashing')
                    return collect(connection, recordings, args.repetitions, args.hold, args.settle)
            self.stage('Guided wearer calibration', capture)
            if robot and not args.no_flash and args.source == 'robot':
                volume = self.stage('Parking robot while the new model trains', lambda: self.park(robot))
        model = self.output / 'model'
        self.stage('Augmenting training repetitions, training, and exporting int8', lambda:
            self.command('training', training_command(ROOT, recordings, model,
                repetitions=args.repetitions, architecture=args.architecture, epochs=args.epochs,
                copies=args.copies, initial_model=args.initial_model)))
        def validate():
            metadata = json.loads((model / 'metadata.json').read_text())
            result = quality_gate(metadata, args.min_accuracy, args.min_recall, args.max_rest_movement)
            if args.drive:
                result['stable_action_recalls'] = stable_action_gate(
                    model / 'test_predictions.csv', args.min_recall, args.max_rest_movement)
            save(self.output / 'validation.json', result)
            self.report['validation'] = result
            print(f'Held-out int8 accuracy: {result["accuracy"]:.1%}; '
                  f'REST movement rate: {result["rest_false_action_rate"]:.1%}', flush=True)
        self.stage('Checking held-out gestures and REST actions', validate)
        uf2, model_hash = self.stage('Verifying C++ inference and building firmware', lambda: self.build(model))
        if args.no_flash:
            self.report['status'] = 'built_not_flashed'
            print(f'\nFirmware ready: {uf2}\n--no-flash: no deployment was attempted.', flush=True)
            return
        self.stage('Flashing selected robot', lambda: flash_volume(uf2, volume))
        volume.close()
        device = self.stage('Verifying deployed model identity and live inference', lambda:
            wait_for_firmware(robot, model_hash, self.output / 'boot.log', min(30, self.remaining()), args.drive))
        self.report.update(status='live_inference_verified', ready_seconds=time.monotonic() - self.started)
        self.persist()
        print(f'\nRobot is running the new model after {self.report["ready_seconds"]:.1f}s. '
              f'Motors {"ENABLED" if args.drive else "OFF"}.', flush=True)
        if args.monitor_seconds and self.remaining() > 1:
            duration = min(args.monitor_seconds, max(0, self.remaining() - 1))
            self.stage('Displaying live predictions', lambda: self.monitor(device, duration))

    def monitor(self, device, seconds):
        # Use the existing logger in-process so predictions remain visible in the terminal.
        sys.path.insert(0, str(ROOT / 'examples/emg_stream'))
        from monitor_inference import Logger
        serial, _ = serial_api()
        with serial.Serial(device, 115200, timeout=0.2) as connection, \
                (self.output / 'live-console.log').open('wb') as console, \
                (self.output / 'live-predictions.csv').open('w', newline='') as predictions:
            logger = Logger(console, predictions, 4)
            deadline = time.monotonic() + seconds
            while time.monotonic() < deadline:
                logger.feed(connection.read(max(1, min(connection.in_waiting, 4096))))


def arguments(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    commands.add_parser('ports', help='List USB serial devices without opening them')
    for name in ('prepare', 'run'):
        command = commands.add_parser(name)
        command.add_argument('--output', type=Path, help='New session directory (must not already exist)')
        command.add_argument('--backend', choices=('auto', 'docker', 'native'), default='auto')
        command.add_argument('--docker-context', default=os.environ.get('DOCKER_CONTEXT', 'desktop-linux' if sys.platform == 'darwin' else 'default'))
        command.add_argument('--budget', type=float, default=1800 if name == 'prepare' else 480)
        if name == 'prepare':
            command.set_defaults(drive=False)
            command.add_argument('--model-dir', type=Path, default=ROOT / 'examples/emg_stream/model')
            continue
        command.add_argument('--drive', action='store_true', help='Enable gesture driving; default is inference with motors off')
        command.add_argument('--source', choices=('robot', 'receiver'), help='Raw stream source; default robot USB via nRF UART')
        command.add_argument('--emg-port')
        command.add_argument('--robot-port')
        command.add_argument('--baud', type=int, default=230400)
        command.add_argument('--recordings', type=Path, help='Use existing repetition CSVs instead of live calibration')
        command.add_argument('--no-flash', action='store_true', help='Build and verify without opening the robot USB port')
        command.add_argument('--repetitions', type=int, default=4)
        command.add_argument('--hold', type=float, default=3)
        command.add_argument('--settle', type=float, default=1)
        command.add_argument('--epochs', type=int, default=80)
        command.add_argument('--copies', type=int, default=2)
        command.add_argument('--architecture', choices=('basic', 'deep', 'temporal'), default='basic')
        command.add_argument('--initial-model', type=Path)
        command.add_argument('--monitor-seconds', type=float, default=30)
        command.add_argument('--min-accuracy', type=float, default=0.85)
        command.add_argument('--min-recall', type=float, default=0.70)
        command.add_argument('--max-rest-movement', type=float, default=0.05)
    args = parser.parse_args(argv)
    if args.command == 'ports':
        return args
    if not math.isfinite(args.budget) or args.budget <= 0:
        parser.error('budget must be finite and positive')
    if args.command == 'run':
        args.source = args.source or ('receiver' if args.emg_port else 'robot')
        if args.source == 'robot' and args.emg_port:
            parser.error('--emg-port is for --source receiver; use --robot-port for robot capture')
        if args.initial_model:
            args.initial_model = args.initial_model.resolve()
        if args.recordings:
            args.recordings = args.recordings.resolve()
        if args.repetitions < 4 or args.epochs < 1 or args.copies < 0 or args.baud <= 0:
            parser.error('repetitions >= 4, epochs >= 1, copies >= 0, baud > 0 are required')
        for key, minimum in [('hold', 1), ('settle', 0), ('monitor_seconds', 0)]:
            if not math.isfinite(getattr(args, key)) or getattr(args, key) < minimum:
                parser.error(f'{key} must be finite and >= {minimum}')
        for key in ('min_accuracy', 'min_recall', 'max_rest_movement'):
            if not math.isfinite(getattr(args, key)) or not 0 <= getattr(args, key) <= 1:
                parser.error(f'{key} must be between 0 and 1')
    return args


def main(argv=None):
    args = arguments(argv)
    workflow = None
    try:
        if args.command == 'ports':
            available = ports()
            for port in available:
                print(f'{port.device}\t{port.description}\tserial={port.serial_number}')
            if not available:
                print('No serial devices found.')
            return 0
        (ROOT / 'build').mkdir(exist_ok=True)
        with (ROOT / 'build/emg-calibration.lock').open('a') as lock:
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                raise RuntimeError('Another calibration is using the build caches; wait for it to finish')
            workflow = Workflow(args)
            if args.command == 'prepare':
                workflow.prepare()
            else:
                workflow.run()
            workflow.persist()
        print(f'Session artifacts: {workflow.output}', flush=True)
        return 0
    except (Exception, KeyboardInterrupt) as error:
        if workflow:
            workflow.report.update(status='interrupted' if isinstance(error, KeyboardInterrupt) else 'failed',
                                   error=str(error) or 'Interrupted by user')
            workflow.persist()
            print(f'\nStopped. Recordings and logs retained at {workflow.output}', file=sys.stderr)
        print(f'Error: {error or "Interrupted"}', file=sys.stderr)
        return 130 if isinstance(error, KeyboardInterrupt) else 1
    finally:
        if workflow:
            for volume in workflow.volumes:
                volume.close()


if __name__ == '__main__':
    raise SystemExit(main())
