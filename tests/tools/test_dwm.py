"""dwm.exe's drawing (userland/programs/dwm.c) on the host, without a VM: made-up
desktops whose windows move, change and close at random.  Only the parts that
dwm.exe says it drew reach the screen, which must always be what drawing all
of the desktop anew gives (tests/host/dwm.c)."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CC = shutil.which('gcc') or shutil.which('clang')


@unittest.skipUnless(CC, 'no C compiler')
class DwmTest(unittest.TestCase):
    def test_parts_are_what_the_whole_is(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'dwm'
            subprocess.run([CC, '-O2', '-w', '-fno-strict-aliasing', '-fsanitize=undefined', '-fno-sanitize-recover',
                            '-idirafter', str(ROOT / 'userland/include'), '-I', str(ROOT / 'userland/programs'),
                            str(ROOT / 'tests/host/dwm.c'), '-o', str(exe)], check=True)

            def run(seed):
                return subprocess.run([str(exe), str(seed), '80'], capture_output=True, text=True, timeout=300).stdout

            with ThreadPoolExecutor(os.cpu_count() or 2) as pool:
                outs = list(pool.map(run, range(1, 17)))
        for seed, out in enumerate(outs, 1):
            self.assertRegex(out, r'^ok: [1-9]\d* parts, [1-9]\d* whole\n$', f'seed {seed}: {out}')


if __name__ == '__main__':
    unittest.main()
