"""The kernel's consoles and novacon.dll's screen buffers, on the host without a VM."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class ConsoleTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('gcc'), 'host GCC required')
    def test_programs_kernel_and_host(self):
        with tempfile.TemporaryDirectory() as d:
            def cc(src, *flags):
                obj = str(Path(d) / '_'.join(Path(src).with_suffix('.o').parts[-3:]))
                subprocess.run(['gcc', '-g', '-ffunction-sections', '-fdata-sections', *flags, '-c', str(ROOT / src), '-o', obj],
                               check=True)
                return obj
            kernel = [f'-I{ROOT / x}' for x in ('kernel', 'include', 'third_party/lwip/src/include', 'kernel/net/port',
                                                'third_party/mbedtls/include', 'third_party/uacpi/include')]
            vterm = f'-I{ROOT / "third_party/libvterm/include"}'
            objs = [cc('tests/host/console.c', '-w', *kernel), cc('tests/host/console_host.c', '-Wall', vterm)]
            objs += [cc(f'userland/novacon/{n}.c', '-Wall', vterm) for n in ('screen', 'keys')]
            objs += [cc(s.relative_to(ROOT), '-w', vterm) for s in sorted((ROOT / 'third_party/libvterm/src').glob('*.c'))]
            exe = str(Path(d) / 'console')
            subprocess.run(['gcc', *objs, '-Wl,--gc-sections', '-o', exe], check=True)
            result = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('passed', result.stdout)

if __name__ == '__main__':
    unittest.main()
