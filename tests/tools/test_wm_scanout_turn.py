"""Run the scanout arbiter worker against native scheduler and driver stubs."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmScanoutTurnTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_worker_handoff_and_fresh_bitmap(self):
        with tempfile.TemporaryDirectory() as d:
            for profile in ('NOVA_WM_SCENE_TEST', 'NOVA_WM_SCANOUT_DIAG'):
                with self.subTest(profile=profile):
                    exe = Path(d) / 'wm_scanout_turn'
                    subprocess.run(['cc', '-O2', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                                    f'-D{profile}', str(ROOT / 'kernel/um/um_scanout_turn.c'),
                                    str(ROOT / 'tests/host/wm_scanout_turn.c'), '-o', str(exe)], check=True)
                    subprocess.run([str(exe)], check=True)
                    if profile == 'NOVA_WM_SCANOUT_DIAG':
                        subprocess.run([str(exe), 'reject'], check=True)


if __name__ == '__main__':
    unittest.main()
