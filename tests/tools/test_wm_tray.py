"""Verify the ordinary tray snapshot's pixels and acrylic ordering."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmTrayTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_snapshot_pixels_and_early_replay(self):
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'wm_tray'
            sources = ('userland/programs/nova-wm/legacy/dock_view.c', 'kernel/gdi/raster.c',
                       'kernel/gdi/font_inter.c', 'tests/host/wm_tray.c')
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / source) for source in sources), '-o', str(executable)],
                           check=True)
            subprocess.run([str(executable)], check=True)


if __name__ == '__main__':
    unittest.main()
