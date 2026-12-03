"""Compare Notepad's bounded viewport packet to its original painter."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmNotepadTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_viewport_snapshot_pixels(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_notepad'
            sources = ('kernel/apps/notepad_view.c', 'kernel/gdi/raster.c',
                       'kernel/gdi/font_inter.c', 'tests/host/wm_notepad.c')
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / source) for source in sources), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
