"""Check ordinary Welcome snapshot bounds and native/peer raster parity."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmWelcomeTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_snapshot_pixels(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'wm_welcome'
            sources = ('kernel/apps/welcome_view.c', 'kernel/apps/icon_view.c',
                       'kernel/apps/calendar_view.c', 'kernel/gdi/raster.c',
                       'kernel/gdi/font_inter.c', 'tests/host/wm_welcome.c')
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / source) for source in sources), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
