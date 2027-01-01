"""Setup's engine, on the host: userland/programs/setuphost/ with the kernel's
FAT, NTFS and partition code on a disk in memory (tests/host/setup_install.c).
It installs on an empty disk, beside Windows, after shrinking Windows and over
NovaOS keeping drive C:, and the disk fails part way: Windows stays whole."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SetupInstallTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('gcc'), 'host GCC required')
    def test_installs_and_leaves_windows_whole(self):
        with tempfile.TemporaryDirectory() as d:
            inc, exe = Path(d) / 'include', str(Path(d) / 'setup_install')
            inc.mkdir()
            # (the header alone: the other files beside it are Windows' own headers)
            shutil.copy(ROOT / 'userland/include/novasetup.h', inc)
            engine = ROOT / 'userland/programs/setuphost'
            subprocess.run(['gcc', '-O2', '-w', '-fno-strict-aliasing', '-fsanitize=undefined',
                            '-fno-sanitize=alignment', '-fno-sanitize-recover', f'-I{inc}',
                            str(ROOT / 'tests/host/setup_install.c'), str(engine / 'list.c'), str(engine / 'shrink.c'),
                            *(str(ROOT / 'kernel/fs' / f) for f in ('fat.c', 'partition.c', 'volumes.c')),
                            '-o', exe], check=True, capture_output=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-1000:])
            self.assertRegex(r.stdout, r'setup_install: \d+ writes, cut at 1\d points, Windows whole each time')


if __name__ == '__main__':
    unittest.main()
