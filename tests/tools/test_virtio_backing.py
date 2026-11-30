"""Exercise the lifetime gates for RAM-backed VirtIO outputs."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class VirtioBackingTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_generation_pins_aliases_and_reset(self):
        self.run_model('virtio_backing')

    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_acknowledged_alias_retirement(self):
        self.run_model('virtio_alias')

    def run_model(self, name):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / name
            subprocess.run(['cc', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / f'tests/host/{name}.c'), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
