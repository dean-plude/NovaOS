"""Compare Calendar's wire snapshot painter with the existing renderer."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmCalendarTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_snapshot_and_icon_pixels(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_calendar'
            sources = ('kernel/apps/calendar_view.c', 'kernel/gdi/raster.c',
                       'kernel/gdi/font_inter.c', 'tests/host/wm_calendar.c')
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / source) for source in sources), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
