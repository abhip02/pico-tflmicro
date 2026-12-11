from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import deploy


HEADER = 'emg_stream_v2,input=UART0_GP29,format=ASCII,mode=RAW,hz=200,model=OK,classes=4,motors=OFF\n'
STATUS = ('status,state=WARMUP,baud=230400,counter=sender,samples=100,predictions=0,'
          'buffered=4,invalid=25,gaps=0,resets=26,rx_overflows=0,uart_errors=0,inferences_s=0.0\n')


class Connection:
    def __init__(self, lines):
        self.lines = iter(lines)
    def __enter__(self):
        return self
    def __exit__(self, *args):
        pass
    def readline(self, size=1024):
        return next(self.lines, '').encode()


class UsbWorkflowTest(unittest.TestCase):
    def test_bootloader_serial_can_differ_only_at_same_usb_location(self):
        robot = SimpleNamespace(device='/dev/robot', vid=0x2e8a, serial_number='APP', location='0-1')
        for location in ('0-1', '0-2'):
            with self.subTest(location=location), tempfile.TemporaryDirectory() as temp:
                volume = Path(temp)
                state = {'boot': False}
                def connect(device, baud, timeout):
                    if baud == 1200:
                        state['boot'] = True
                    return Connection([HEADER])
                with patch.object(deploy, 'serial_api', return_value=(SimpleNamespace(Serial=connect), None)), \
                        patch.object(deploy, 'ports', side_effect=lambda: [] if state['boot'] else [robot]), \
                        patch.object(deploy, 'boot_volumes', side_effect=lambda: {volume} if state['boot'] else set()), \
                        patch.object(deploy, 'usb_serial_for_volume', return_value='BOOTROM'), \
                        patch.object(deploy, 'usb_location_for_volume', return_value=location, create=True):
                    if location == '0-1':
                        with deploy.enter_bootsel(robot) as pinned:
                            self.assertEqual(pinned.path, volume)
                    else:
                        with self.assertRaisesRegex(ValueError, 'different robot'):
                            deploy.enter_bootsel(robot)

    def test_bootsel_accepts_identified_status_when_older_firmware_does_not_repeat_banner(self):
        robot = SimpleNamespace(device='/dev/robot', vid=0x2e8a, serial_number='ABC')
        state = {'boot': False}
        def connect(device, baud, timeout):
            if baud == 1200:
                state['boot'] = True
            return Connection([STATUS])
        with tempfile.TemporaryDirectory() as temp:
            volume = Path(temp)
            with patch.object(deploy, 'serial_api', return_value=(SimpleNamespace(Serial=connect), None)), \
                    patch.object(deploy, 'ports', side_effect=lambda: [] if state['boot'] else [robot]), \
                    patch.object(deploy, 'boot_volumes', side_effect=lambda: {volume} if state['boot'] else set()), \
                    patch.object(deploy, 'usb_serial_for_volume', return_value='ABC'):
                with deploy.enter_bootsel(robot, timeout=0.02) as pinned:
                    self.assertEqual(pinned.path, volume)

    def test_reset_correlates_usb_serial_before_pinning_mount(self):
        robot = SimpleNamespace(device='/dev/robot', vid=0x2e8a, serial_number='ABC')
        for disk_serial in ('ABC', 'OTHER'):
            with self.subTest(serial=disk_serial), tempfile.TemporaryDirectory() as temp:
                volume = Path(temp)
                state = {'boot': False}
                def connect(device, baud, timeout):
                    self.assertEqual(device, '/dev/robot')
                    if baud == 1200:
                        state['boot'] = True
                    return Connection([HEADER])
                serial = SimpleNamespace(Serial=connect)
                with patch.object(deploy, 'serial_api', return_value=(serial, None)), \
                        patch.object(deploy, 'ports', side_effect=lambda: [] if state['boot'] else [robot]), \
                        patch.object(deploy, 'boot_volumes', side_effect=lambda: {volume} if state['boot'] else set()), \
                        patch.object(deploy, 'usb_serial_for_volume', return_value=disk_serial):
                    if disk_serial == 'ABC':
                        with deploy.enter_bootsel(robot) as pinned:
                            self.assertEqual(pinned.path, volume)
                            pinned.check()
                    else:
                        with self.assertRaisesRegex(ValueError, 'different robot'):
                            deploy.enter_bootsel(robot)

    def test_reboot_tracks_serial_across_changed_port_and_requires_capture_protocol(self):
        robot = SimpleNamespace(device='/dev/old', vid=0x2e8a, serial_number='ABC')
        new = SimpleNamespace(device='/dev/new', vid=0x2e8a, serial_number='ABC')
        lines = [HEADER, 'model_sha256,123\n', 'calibration_protocol,1\n',
                 'prediction,1,200,39,REST,1,2,NO_ACTION,NO_ACTION,1000,0,0,0,1\n']
        def connect(device, baud, timeout):
            self.assertEqual(device, '/dev/new')
            return Connection(lines)
        serial = SimpleNamespace(Serial=connect, SerialException=OSError)
        with tempfile.TemporaryDirectory() as temp, \
                patch.object(deploy, 'serial_api', return_value=(serial, None)), \
                patch.object(deploy, 'ports', return_value=[new]):
            log = Path(temp) / 'boot.log'
            self.assertEqual(deploy.wait_for_firmware(robot, '123', log, require_capture=True), '/dev/new')
            self.assertIn('calibration_protocol,1', log.read_text())


if __name__ == '__main__':
    unittest.main()
