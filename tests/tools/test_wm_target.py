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

    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_virtual_mixed_dpi_scanout_matches_legacy(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_virtual_target'
            sources = ('kernel/um/um_wm_target.c', 'kernel/gdi/gdi.c', 'kernel/gdi/raster.c',
                       'kernel/gdi/present.c', 'kernel/gdi/font_inter.c',
                       'tests/host/wm_virtual_target.c')
            subprocess.run(['cc', '-O2', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            '-DNOVA_WM_SCENE_TEST',
                            *(str(ROOT / source) for source in sources), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
