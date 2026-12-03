"""Compare the pure stack and focus selectors to the previous WM choices."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmStackPolicyTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_focus_and_modal_selection(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'wm_stack_policy'
            subprocess.run(['cc', '-std=c11', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'kernel/wm/stack_policy.c'),
                            str(ROOT / 'tests/host/wm_stack_policy.c'), '-o', str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
