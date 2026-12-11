import os
from pathlib import Path
import subprocess
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[2] / 'scripts/build-emg-calibration-container.sh'


class BuildScriptTest(unittest.TestCase):
    def test_docker_cid_without_newline_does_not_turn_success_into_failure(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            docker = root / 'docker'
            docker.write_text('''#!/usr/bin/env python3
import os, sys
from pathlib import Path
if sys.argv[1] == 'run':
    Path(sys.argv[sys.argv.index('--cidfile') + 1]).write_text('a' * 64)
    raise SystemExit(int(os.environ.get('BUILD_EXIT', '0')))
if sys.argv[1:3] == ['rm', '-f']:
    Path(os.environ['CLEANED']).write_text(sys.argv[3])
''')
            docker.chmod(0o755)
            for exit_code in (0, 7):
                output = root / str(exit_code)
                output.mkdir()
                cleaned = output / 'cleaned'
                result = subprocess.run(['bash', str(SCRIPT), str(root), str(output)],
                    env={**os.environ, 'PATH': str(root) + os.pathsep + os.environ['PATH'],
                         'CLEANED': str(cleaned), 'BUILD_EXIT': str(exit_code)}, capture_output=True, text=True)
                self.assertEqual(result.returncode, exit_code, result.stderr)
                self.assertEqual(cleaned.read_text(), 'a' * 64)


if __name__ == '__main__':
    unittest.main()
