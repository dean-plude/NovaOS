"""Check explicit Win32 visibility decisions and the synchronous lease bounds."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmVisibilityTxnTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_visibility_focus_and_lease(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_visibility_txn'
            sources = ('kernel/wm/visibility_txn.c', 'kernel/wm/focus_txn.c',
                       'tests/host/wm_frame_metrics.c',
                       'kernel/wm/stack_policy.c', 'kernel/wm/geometry_txn.c',
                       'kernel/wm/geometry.c', 'tests/host/wm_visibility_txn.c')
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / source) for source in sources), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
