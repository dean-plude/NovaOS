"""Compare App Store viewport rendering byte for byte on the host."""

from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmStoreViewTests(unittest.TestCase):
    def test_native_and_snapshot_pixels(self):
        sources = ('kernel/apps/store_view.c', 'kernel/apps/ui_scroll_view.c', 'kernel/gdi/raster.c',
                   'kernel/gdi/font_inter.c', 'tests/host/wm_store_view.c')
        with tempfile.TemporaryDirectory() as temporary:
            binary = Path(temporary) / 'wm_store_view'
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / path) for path in sources), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
