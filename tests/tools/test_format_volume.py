"""Formatting as fmifs.dll does it, on the host: userland/fmifs/'s format code
on a volume inside a disk image (tests/host/format_volume.c), and the NTFS
volume it makes checked by scripts/ntfs-check.py."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class FormatVolumeTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('gcc'), 'host GCC required')
    def test_formats_without_reading_old_data(self):
        with tempfile.TemporaryDirectory() as d:
            exe, img = str(Path(d) / 'format_volume'), str(Path(d) / 'ntfs.img')
            subprocess.run(['gcc', '-O2', '-w', '-fno-strict-aliasing', str(ROOT / 'tests/host/format_volume.c'),
                            *(str(ROOT / 'userland/fmifs' / f) for f in ('format.c', 'ntfs_format.c', 'fat.c')),
                            '-o', exe], check=True, capture_output=True)
            r = subprocess.run([exe, img], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-1000:])
            r = subprocess.run([sys.executable, '-I', str(ROOT / 'scripts/ntfs-check.py'), img], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-1000:])


if __name__ == '__main__':
    unittest.main()
