from pathlib import Path
import subprocess
import sys
import unittest


CLI = Path(__file__).with_name('run.py')


class CliTest(unittest.TestCase):
    def test_help_lists_end_to_end_commands(self):
        result = subprocess.run([sys.executable, str(CLI), '--help'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        for command in ('prepare', 'run', 'ports'):
            self.assertIn(command, result.stdout)

    def test_invalid_timing_and_split_are_rejected_before_io(self):
        for args in [('--repetitions', '2'), ('--hold', 'nan'), ('--budget', '0'), ('--copies', '-1')]:
            result = subprocess.run([sys.executable, str(CLI), 'run', *args], capture_output=True, text=True)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn('error:', result.stderr)


if __name__ == '__main__':
    unittest.main()
