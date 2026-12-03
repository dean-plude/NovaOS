"""Exercise the consent gate for the enrolled compositor on the host."""

from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmConsentRoleTests(unittest.TestCase):
    def test_park_and_rejoin_gate(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'wm_consent_role'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/host/wm_consent_role.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
