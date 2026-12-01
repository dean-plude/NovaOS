"""Check ordinary Win32 client hit selection for both mouse buttons."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmClickTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_hit_order(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'wm_click'
            sources = ('kernel/wm/frame.c', 'kernel/wm/geometry.c', 'kernel/gdi/raster.c', 'kernel/gdi/font_inter.c',
                       'tests/host/wm_click.c')
            subprocess.run(['cc', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / source) for source in sources), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
