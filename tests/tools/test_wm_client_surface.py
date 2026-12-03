"""Check the Win32 client painter's clipping, bitmap reads and row blits."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmClientSurfaceTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_clipped_rows_and_read_failure(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_client_surface'
            subprocess.run(['cc', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'kernel/wm/client_surface.c'),
                            str(ROOT / 'tests/host/wm_client_surface.c'), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
