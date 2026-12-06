"""Check the scanout copy and mixed-DPI downsampling on the host."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GdiPresentTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_partial_scanout_copy(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'gdi_present'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'kernel/gdi/present.c'),
                            str(ROOT / 'tests/host/gdi_present.c'), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
