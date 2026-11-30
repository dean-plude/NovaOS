"""Verify the bounded capture and application of native compositor pixels."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmTargetTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_staged_rows_and_atomic_rejection(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_target'
            subprocess.run(['cc', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'kernel/um/um_wm_target.c'),
                            str(ROOT / 'kernel/gdi/present.c'),
                            str(ROOT / 'tests/host/wm_target.c'), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
