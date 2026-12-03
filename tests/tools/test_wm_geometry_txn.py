"""Verify the caption geometry transaction's state and lifetime checks."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmGeometryTxnTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_decisions_and_lifetime(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_geometry_txn'
            sources = ('kernel/wm/geometry.c', 'kernel/wm/geometry_txn.c',
                       'tests/host/wm_frame_metrics.c', 'tests/host/wm_geometry_txn.c')
            subprocess.run(['cc', '-std=c11', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            *(str(ROOT / source) for source in sources), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
