"""Exercise the desktop rasterizer with a caller-owned RAM target."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GdiRasterTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_frame_and_cursor(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'gdi_raster'
            subprocess.run(['cc', '-std=c11', '-ffreestanding',
                            str(ROOT / 'kernel/gdi/raster.c'),
                            str(ROOT / 'kernel/gdi/font_inter.c'),
                            str(ROOT / 'tests/host/gdi_raster.c'), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
