"""Verify next-focus selection and the shared private transaction lifetime."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmFocusTxnTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_focus_and_geometry_lease(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_focus_txn'
            sources = ('kernel/wm/focus_txn.c', 'kernel/wm/stack_policy.c',
                       'tests/host/wm_frame_metrics.c',
                       'kernel/wm/geometry_txn.c', 'kernel/wm/geometry.c',
                       'tests/host/wm_focus_txn.c')
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / source) for source in sources), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
