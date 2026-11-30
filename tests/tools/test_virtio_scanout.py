"""Exercise VirtIO scanout retirement and guarded transfer phases."""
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
            for name in ('virtio_scanout', 'virtio_flush', 'virtio_direct', 'virtio_reset_proof'):
                with self.subTest(name=name):
                    exe = Path(d) / name
                    subprocess.run(['cc', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                                    str(ROOT / 'tests/host' / f'{name}.c'), '-o', str(exe)], check=True)
                    subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
