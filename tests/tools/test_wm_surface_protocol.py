"""Check the compositor surface protocol's byte cap and slice bounds."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmSurfaceProtocolTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_reject_invalid_slices(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_surface_protocol'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/host/wm_surface_protocol.c'), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
