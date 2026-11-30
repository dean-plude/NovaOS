"""Exercise retirement tracking for the VirtIO driver's scanout writes."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class VirtioScanoutTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_fence_results_and_queue_epochs(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'virtio_scanout'
            subprocess.run(['cc', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/host/virtio_scanout.c'), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
