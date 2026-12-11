from pathlib import Path
import struct
import tempfile
from types import SimpleNamespace
import unittest

from deploy import (select_port, new_boot_volume, validate_uf2, verify_boot_lines,
                    flash_volume, BootVolume, verify_embedded_model, usb_serial_in_tree)


class DeployTest(unittest.TestCase):
    def test_disk_identity_uses_nearest_usb_parent_not_hub(self):
        robot = {'USB Serial Number': 'ROBOT', 'IORegistryEntryChildren': [{'BSD Name': 'disk7'}]}
        hub = {'USB Serial Number': 'HUB', 'IORegistryEntryChildren': [robot]}
        self.assertEqual(usb_serial_in_tree([hub, robot], 'disk7'), 'ROBOT')
        with self.assertRaises(ValueError):
            usb_serial_in_tree([hub], 'disk8')

    def test_ambiguous_ports_are_never_guessed(self):
        robot = SimpleNamespace(device='/dev/robot', vid=0x2e8a, description='Pico', serial_number='abc')
        nrf = SimpleNamespace(device='/dev/nrf', vid=0x239a, description='nRF52840', serial_number='xyz')
        self.assertEqual(select_port([robot, nrf], 'robot').device, '/dev/robot')
        self.assertEqual(select_port([robot, nrf], 'emg').device, '/dev/nrf')
        with self.assertRaises(ValueError):
            select_port([robot, robot], 'robot')
        with self.assertRaises(ValueError):
            select_port([nrf], 'robot')
        with self.assertRaises(ValueError):
            select_port([robot, nrf], 'emg', explicit='/dev/missing')

    def test_only_a_unique_new_rp2040_mount_can_be_selected(self):
        self.assertIsNone(new_boot_volume({Path('/old')}, {Path('/old')}))
        self.assertEqual(new_boot_volume({Path('/old')}, {Path('/old'), Path('/new')}), Path('/new'))
        with self.assertRaises(ValueError):
            new_boot_volume(set(), {Path('/one'), Path('/two')})

    def uf2(self):
        block = bytearray(512)
        struct.pack_into('<8I', block, 0, 0x0a324655, 0x9e5d5157, 0x2000,
                         0x10000000, 256, 0, 1, 0xe48bff56)
        struct.pack_into('<I', block, 508, 0x0ab16f30)
        return bytes(block)

    def test_invalid_uf2_cannot_touch_the_flash_volume(self):
        self.assertIsNone(validate_uf2(self.uf2()))
        for data in [b'', b'x' * 512, self.uf2()[:-1]]:
            with self.assertRaises(ValueError):
                validate_uf2(data)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            model = root / 'bad.uf2'
            model.write_bytes(b'broken')
            volume = root / 'volume'
            volume.mkdir()
            (volume / 'INFO_UF2.TXT').write_text('Board-ID: RPI-RP2\n')
            with self.assertRaises(ValueError):
                with BootVolume.open(volume, 'abc') as pinned:
                    flash_volume(model, pinned)
            self.assertFalse((volume / 'calibration.uf2').exists())

    def test_uf2_must_contain_the_actual_model_bytes(self):
        block = bytearray(self.uf2())
        block[32:40] = b'MODEL123'
        verify_embedded_model(bytes(block), b'MODEL123')
        with self.assertRaises(ValueError):
            verify_embedded_model(bytes(block), b'OLDMODEL')

    def test_flash_copies_only_validated_uf2(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            model = root / 'model.uf2'
            model.write_bytes(self.uf2())
            volume = root / 'volume'
            volume.mkdir()
            (volume / 'INFO_UF2.TXT').write_text('Board-ID: RPI-RP2\n')
            with BootVolume.open(volume, 'abc') as pinned:
                flash_volume(model, pinned)
            self.assertEqual((volume / 'calibration.uf2').read_bytes(), self.uf2())

    def test_replaced_mount_cannot_receive_firmware(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            volume = root / 'volume'
            volume.mkdir()
            (volume / 'INFO_UF2.TXT').write_text('Board-ID: RPI-RP2\n')
            model = root / 'model.uf2'
            model.write_bytes(self.uf2())
            with BootVolume.open(volume, 'abc') as pinned:
                volume.rename(root / 'old')
                volume.mkdir()
                (volume / 'INFO_UF2.TXT').write_text('Board-ID: RPI-RP2\n')
                with self.assertRaises(ValueError):
                    flash_volume(model, pinned)
                self.assertFalse((volume / 'calibration.uf2').exists())

    def test_boot_requires_correct_hash_initialized_model_and_live_prediction(self):
        lines = ['emg_stream_v2,input=UART0_GP29,format=ASCII,mode=RAW,hz=200,model=OK,classes=4,motors=OFF',
                 'model_sha256,abc', 'prediction,1,200,39,REST,0.99,1,NO_ACTION,NO_ACTION,1000,0,0,0,1']
        self.assertTrue(verify_boot_lines(lines, 'abc'))
        for bad in [lines[:2], lines[1:], [lines[0], 'model_sha256,wrong', lines[2]]]:
            self.assertFalse(verify_boot_lines(bad, 'abc'))
        with self.assertRaises(ValueError):
            verify_boot_lines([lines[0].replace('model=OK', 'model=FAILED')], 'abc')
        with self.assertRaises(ValueError):
            verify_boot_lines([lines[0].replace('UART0_GP29', 'USB_TEST')], 'abc')
        self.assertFalse(verify_boot_lines([lines[2], lines[0], lines[1]], 'abc'))
        self.assertFalse(verify_boot_lines([*lines[:2], lines[2].replace(',200,39,', ',bad,bad,')], 'abc'))


if __name__ == '__main__':
    unittest.main()
