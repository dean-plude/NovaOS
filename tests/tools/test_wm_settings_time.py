"""Check Settings Time & language geometry, validation and stock pixel parity."""

from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmSettingsTimeTests(unittest.TestCase):
    def test_time_language_pixels(self):
        sources = ('kernel/apps/settings_view.c', 'kernel/apps/icon_view.c', 'kernel/apps/calendar_view.c',
                   'kernel/apps/ui_scroll_view.c', 'kernel/wm/wallpaper_view.c',
                   'kernel/gdi/raster.c', 'kernel/gdi/font_inter.c',
                   'tests/host/wm_settings_time.c')
        with tempfile.TemporaryDirectory() as temporary:
            binary = Path(temporary) / 'wm_settings_time'
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / path) for path in sources), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
