"""Smoke-render Accounts overview and masked account forms on the host."""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmSettingsAccountsTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_accounts_render(self):
        sources = ('kernel/apps/settings_view.c', 'kernel/apps/icon_view.c', 'kernel/apps/calendar_view.c',
                   'kernel/apps/ui_scroll_view.c', 'kernel/wm/wallpaper_view.c', 'kernel/gdi/raster.c',
                   'kernel/gdi/font_inter.c', 'tests/host/wm_settings_accounts.c')
        with tempfile.TemporaryDirectory() as d:
            binary = Path(d) / 'wm_settings_accounts'
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / p) for p in sources), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
