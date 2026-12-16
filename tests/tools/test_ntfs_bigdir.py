"""One large folder on NTFS, on the host: the real kernel/fs/ntfs.c on a RAM
disk (tests/host/ntfs_bigdir.c).  7,000 files are made in one folder, some
renamed and some deleted; each change must touch only the index blocks it
changes (it once read and rewrote the folder's whole index every time:
Steam's update, about 7,000 files, took ten minutes on CI), every file must
be found again after a remount, and the volume must pass
scripts/ntfs-check.py."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class NtfsBigFolderTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('gcc'), 'host GCC required')
    def test_seven_thousand_files_in_one_folder(self):
        with tempfile.TemporaryDirectory() as d:
            exe = str(Path(d) / 'ntfs_bigdir')
            subprocess.run(['gcc', '-O2', '-w', f'-I{ROOT / "kernel"}', f'-I{ROOT / "include"}',
                            str(ROOT / 'tests/host/ntfs_bigdir.c'), '-o', exe], check=True, capture_output=True)
            checker = f'{sys.executable} -I {ROOT / "scripts/ntfs-check.py"}'
            r = subprocess.run([exe, checker, str(Path(d) / 'out.img'), '7000'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-1000:])
            self.assertIn('ntfs_bigdir: 7000 files, 0 bad', r.stdout)
            self.assertRegex(r.stdout, r'0 error\(s\)')
            # what the device saw, not the clock: it was 11,700 MB read and
            # 7,800 MB written for the creates when the whole index was
            # rewritten each time; about 380 and 110 now
            m = re.search(r'create 7000 files: \d+ ms, (\d+) MB read, (\d+) MB written', r.stdout)
            self.assertTrue(m, r.stdout[-2000:])
            self.assertLess(int(m.group(1)), 1000, m.group(0))
            self.assertLess(int(m.group(2)), 300, m.group(0))
            m = re.search(r'rename and delete: \d+ ms, (\d+) MB read, (\d+) MB written', r.stdout)
            self.assertTrue(m, r.stdout[-2000:])
            self.assertLess(int(m.group(2)), 60, m.group(0))


if __name__ == '__main__':
    unittest.main()
