"""Check extracted window geometry against the previous WM decisions."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmGeometryTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_drag_resize_and_snap(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_geometry'
            subprocess.run(['cc', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'kernel/wm/geometry.c'),
                            str(ROOT / 'tests/host/wm_frame_metrics.c'),
                            str(ROOT / 'tests/host/wm_geometry.c'), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
