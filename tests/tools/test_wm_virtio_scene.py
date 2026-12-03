"""Check the exact synchronous 2D completion gate on the host."""

from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmVirtioSceneTests(unittest.TestCase):
    def test_transfer_before_verified_flush(self):
        with tempfile.TemporaryDirectory() as temporary:
            binary = Path(temporary) / 'wm_virtio_scene'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/host/wm_virtio_scene.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
