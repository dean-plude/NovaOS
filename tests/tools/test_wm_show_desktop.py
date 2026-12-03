"""Check Win+D stack ordering and restore identity filtering."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WmShowDesktopTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "host C compiler required")
    def test_minimize_and_restore_plan(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / "wm_show_desktop"
            sources = ("kernel/wm/show_desktop.c", "tests/host/wm_show_desktop.c")
            subprocess.run(["cc", "-std=c11", "-ffreestanding", "-Wall", "-Wextra", "-Werror",
                            *(str(ROOT / source) for source in sources), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
