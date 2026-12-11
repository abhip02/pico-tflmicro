"""Conservative serial discovery and automatic RP2040 UF2 deployment."""
import errno
import getpass
import math
import os
from pathlib import Path
import plistlib
import re
import struct
import subprocess
import sys
import time

from capture import LABELS


def serial_api():
    try:
        import serial
        from serial.tools import list_ports
    except ImportError as error:
        raise RuntimeError('Install examples/emg_calibration/requirements.txt in the training environment') from error
    return serial, list_ports


def ports():
    return list(serial_api()[1].comports())


def select_port(available, role, explicit=None, exclude=None):
    if explicit:
        matches = [p for p in available if p.device == explicit]
    elif role == 'robot':
        matches = [p for p in available if p.vid == 0x2e8a and p.device != exclude]
    else:
        matches = [p for p in available if p.device != exclude and p.vid != 0x2e8a and
                   (p.vid in (0x239a, 0x1b4f) or
                    any(s in p.description.lower() for s in ('nrf', 'sparkfun')))]
    if len(matches) != 1:
        raise ValueError(f'Cannot uniquely identify {role} port; use --{role}-port. '
                         f'Available: {[(p.device, p.description) for p in available]}')
    return matches[0]


def boot_volumes():
    roots = [Path('/Volumes')] if sys.platform == 'darwin' else [
        Path('/media') / getpass.getuser(), Path('/run/media') / getpass.getuser(), Path('/mnt')]
    result = set()
    for root in roots:
        if root.is_dir():
            for path in root.iterdir():
                try:
                    if 'Board-ID: RPI-RP2' in (path / 'INFO_UF2.TXT').read_text():
                        result.add(path)
                except (OSError, UnicodeError):
                    pass
    return result


def new_boot_volume(before, after):
    candidates = after - before
    if len(candidates) > 1:
        raise ValueError('Multiple RP2040 drives appeared; refusing to guess the flash target')
    return next(iter(candidates), None)


def usb_property_in_tree(tree, disk_name, property_name):
    matches = set()
    def walk(node, parent_value=None):
        value = node.get(property_name, parent_value)
        if node.get('BSD Name') == disk_name and value is not None:
            matches.add(value)
        for child in node.get('IORegistryEntryChildren', []):
            walk(child, value)
    for node in tree:
        walk(node)
    if len(matches) != 1:
        raise ValueError('Cannot associate mounted RP2040 disk with one USB serial number')
    return matches.pop()


def usb_serial_in_tree(tree, disk_name):
    return usb_property_in_tree(tree, disk_name, 'USB Serial Number')


def usb_location_for_volume(volume):
    def output(command):
        return subprocess.run(command, check=True, capture_output=True, timeout=5).stdout
    if sys.platform == 'darwin':
        from serial.tools.list_ports_osx import location_to_string
        disk = plistlib.loads(output(['diskutil', 'info', '-plist', str(volume)]))
        name = disk.get('ParentWholeDisk', disk['DeviceIdentifier'])
        tree = plistlib.loads(output(['ioreg', '-a', '-r', '-c', 'IOUSBHostDevice', '-l']))
        return location_to_string(usb_property_in_tree(tree, name, 'locationID'))
    source = output(['findmnt', '-n', '-o', 'SOURCE', '--target', str(volume)]).decode().strip()
    device_path = output(['udevadm', 'info', '--query=path', '--name', source]).decode().strip()
    locations = [part for part in device_path.split('/') if re.fullmatch(r'\d+-\d+(?:\.\d+)*', part)]
    if not locations:
        raise ValueError('Cannot determine boot disk USB port location')
    return locations[-1]


def usb_serial_for_volume(volume):
    """Resolve the mounted disk to its parent USB device, not merely its label."""
    def output(command):
        return subprocess.run(command, check=True, capture_output=True, timeout=5).stdout
    if sys.platform == 'darwin':
        disk = plistlib.loads(output(['diskutil', 'info', '-plist', str(volume)]))
        name = disk.get('ParentWholeDisk', disk['DeviceIdentifier'])
        tree = plistlib.loads(output(['ioreg', '-a', '-r', '-c', 'IOUSBHostDevice', '-l']))
        return usb_serial_in_tree(tree, name)
    source = output(['findmnt', '-n', '-o', 'SOURCE', '--target', str(volume)]).decode().strip()
    properties = output(['udevadm', 'info', '--query=property', '--name', source]).decode().splitlines()
    matches = [p.split('=', 1)[1] for p in properties if p.startswith('ID_SERIAL_SHORT=')]
    if len(matches) != 1:
        raise ValueError('Cannot determine USB serial number for mounted RP2040 disk')
    return matches[0]


class BootVolume:
    """Hold the original mount open so path reuse cannot redirect a flash."""
    def __init__(self, path, serial_number, fd):
        self.path, self.serial_number, self.fd = Path(path), serial_number, fd

    @classmethod
    def open(cls, path, serial_number):
        return cls(path, serial_number, os.open(path, os.O_RDONLY | os.O_DIRECTORY))

    def check(self):
        original, current = os.fstat(self.fd), self.path.stat()
        if (original.st_dev, original.st_ino) != (current.st_dev, current.st_ino):
            raise ValueError('Parked robot mount was replaced; refusing to flash')

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.close()


def enter_bootsel(robot, timeout=15):
    """Identify existing EMG firmware, then park this robot before posing gestures."""
    serial, _ = serial_api()
    if not robot.serial_number:
        raise ValueError('Automatic flashing requires the robot USB serial number')
    with serial.Serial(robot.device, 115200, timeout=0.2) as port:
        deadline = time.monotonic() + min(5, timeout)
        while time.monotonic() < deadline:
            line = port.readline(1024)
            if line.startswith(b'emg_stream_v2,') or is_emg_status(line):
                break
        else:
            raise RuntimeError('Selected robot did not identify as EMG firmware. Install an emg_stream '
                               'firmware once using B/RESET, then retry. Close other serial monitors.')
    before = boot_volumes()
    with serial.Serial(robot.device, 1200, timeout=0.2) as port:
        port.dtr = False
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        volume = new_boot_volume(before, boot_volumes())
        still_running = any(p.serial_number == robot.serial_number for p in ports())
        if volume and not still_running:
            pinned = BootVolume.open(volume, robot.serial_number)
            try:
                same_serial = usb_serial_for_volume(volume).casefold() == robot.serial_number.casefold()
                # RP2040 ROM BOOTSEL exposes a different serial from the app's
                # flash-chip ID. In that case bind to the unchanged physical port.
                same_location = (getattr(robot, 'location', None) and
                                 usb_location_for_volume(volume) == robot.location) if not same_serial else False
                if not same_serial and not same_location:
                    raise ValueError('New boot volume belongs to a different robot; refusing to flash')
                pinned.check()
                return pinned
            except BaseException:
                pinned.close()
                raise
        time.sleep(0.2)
    raise TimeoutError('Robot did not mount in BOOTSEL mode. The installed firmware must support '
                       'the Pico SDK 1200-baud USB reset, and the OS must mount its RP2040 drive.')


def is_emg_status(line):
    """Older stream firmware only emits its banner on initial USB connection."""
    if not line.startswith(b'status,'):
        return False
    try:
        fields = dict(item.split('=', 1) for item in line.decode('ascii').strip().split(',')[1:])
        counts = [int(fields[key]) for key in ('samples', 'predictions', 'buffered', 'invalid',
                                              'gaps', 'resets', 'rx_overflows', 'uart_errors')]
        return (fields['state'] in ('WAITING', 'WARMUP', 'RUNNING', 'MODEL_FAILED') and
                fields['counter'] in ('sender', 'local', 'unknown') and
                int(fields['baud']) in (115200, 230400) and min(counts) >= 0 and
                math.isfinite(float(fields['inferences_s'])) and float(fields['inferences_s']) >= 0)
    except (ValueError, KeyError, UnicodeError):
        return False


def validate_uf2(data):
    if not data or len(data) % 512:
        raise ValueError('Empty or truncated UF2 file')
    count = len(data) // 512
    seen = set()
    for offset in range(0, len(data), 512):
        a, b, flags, address, size, index, total, family = struct.unpack_from('<8I', data, offset)
        end = struct.unpack_from('<I', data, offset + 508)[0]
        if (a != 0x0a324655 or b != 0x9e5d5157 or end != 0x0ab16f30 or
                not flags & 0x2000 or flags & 1 or family != 0xe48bff56 or
                not 0 < size <= 476 or not 0x10000000 <= address < address + size <= 0x11000000 or
                total != count or index >= count or index in seen):
            raise ValueError('Invalid RP2040 flash UF2 block')
        seen.add(index)


def verify_embedded_model(data, model):
    validate_uf2(data)
    blocks = []
    for offset in range(0, len(data), 512):
        address, size = struct.unpack_from('<2I', data, offset + 12)
        blocks.append((address, data[offset + 32:offset + 32 + size]))
    previous = None
    chunks, chunk = [], bytearray()
    for address, payload in sorted(blocks):
        if previous is not None and address < previous:
            raise ValueError('Overlapping UF2 flash addresses')
        if previous != address and chunk:
            chunks.append(bytes(chunk))
            chunk.clear()
        chunk.extend(payload)
        previous = address + len(payload)
    chunks.append(bytes(chunk))
    if not model or not any(model in data for data in chunks):
        raise ValueError('Compiled firmware does not contain this session model; stale build rejected')


def flash_volume(firmware, volume):
    data = Path(firmware).read_bytes()
    validate_uf2(data)
    volume.check()
    info_fd = os.open('INFO_UF2.TXT', os.O_RDONLY | os.O_NOFOLLOW, dir_fd=volume.fd)
    with os.fdopen(info_fd) as info:
        board_id = info.read()
    if 'Board-ID: RPI-RP2' not in board_id:
        raise ValueError('Selected volume is not an RP2040 boot drive')
    fd = os.open('calibration.uf2', os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW,
                 0o644, dir_fd=volume.fd)
    with os.fdopen(fd, 'wb') as target:
        target.write(data)
        target.flush()
        try:
            os.fsync(target.fileno())
        except OSError as error:
            # The ROM may disconnect as soon as all UF2 blocks arrive. Actual
            # success still requires the exact model fingerprint after reboot.
            if error.errno not in (errno.ENODEV, errno.ENXIO):
                raise


def verify_boot_lines(lines, expected_hash, drive=False):
    initialized = identity = prediction = False
    for line in lines:
        if line.startswith('emg_stream_v2,'):
            initialized = identity = prediction = False
            fields = dict(item.split('=', 1) for item in line.split(',')[1:] if '=' in item)
            if fields.get('model') != 'OK' or fields.get('classes') != '4':
                raise ValueError('Robot model initialization failed or class count is wrong')
            if fields.get('motors') != ('ENABLED' if drive else 'OFF'):
                raise ValueError('Robot motor configuration does not match this run')
            for key, value in [('input', 'UART0_GP29'), ('format', 'ASCII'), ('mode', 'RAW'), ('hz', '200')]:
                if fields.get(key) != value:
                    raise ValueError(f'Robot input configuration is wrong: {key}')
            initialized = True
        if initialized and line.strip() == f'model_sha256,{expected_hash}':
            identity = True
        if initialized and identity and line.startswith('prediction,'):
            fields = line.split(',')
            try:
                integers = [int(fields[i]) for i in (1, 2, 3, 9)]
                numbers = [float(fields[i]) for i in (5, 6, 10, 11, 12, 13)]
                prediction |= (len(fields) == 14 and fields[4] in LABELS and
                               integers[0] > 0 and min(integers) >= 0 and
                               all(math.isfinite(x) for x in numbers) and numbers[1] >= 0 and
                               all(0 <= numbers[i] <= 1 for i in (0, 2, 3, 4, 5)) and
                               abs(sum(numbers[2:]) - 1) < 0.03 and
                               fields[7] in (*LABELS[:3], 'NO_ACTION') and
                               fields[8] in (*LABELS[:3], 'NO_ACTION'))
            except (ValueError, IndexError):
                pass
    return initialized and identity and prediction


def wait_for_firmware(robot, expected_hash, log, timeout=30, drive=False, require_capture=False):
    serial, _ = serial_api()
    deadline = time.monotonic() + timeout
    serial_number = getattr(robot, 'serial_number', None)
    with Path(log).open('w') as destination:
        while time.monotonic() < deadline:
            candidates = [p for p in ports() if p.vid == 0x2e8a and
                          (p.serial_number == serial_number if serial_number else p.device == robot.device)]
            if len(candidates) > 1:
                raise ValueError('Multiple robot serial interfaces match; refusing ambiguous verification')
            if not candidates:
                time.sleep(0.2)
                continue
            try:
                connection = serial.Serial(candidates[0].device, 115200, timeout=0.2)
            except serial.SerialException:
                time.sleep(0.2)
                continue
            lines = []
            with connection:
                while time.monotonic() < deadline:
                    line = connection.readline(2048).decode('utf-8', errors='replace').strip()
                    if line:
                        destination.write(line + '\n')
                        destination.flush()
                        lines.append(line)
                        if (verify_boot_lines(lines, expected_hash, drive) and
                                (not require_capture or 'calibration_protocol,1' in lines)):
                            return candidates[0].device
    raise TimeoutError(f'Firmware copied, but matching model and live predictions were not verified. See {log}')
