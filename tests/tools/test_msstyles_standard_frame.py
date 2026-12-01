"""Check standard WINDOW properties never resolve Aqua private frame IDs."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
MODEL = ROOT / "userland/uxtheme"
PROBE = ROOT / "tests/host/msstyles_standard_frame.c"
FIXTURE_ENV = "NOVA_MSSTYLES_STANDARD_FIXTURE"
LOG_ENV = "NOVA_MSSTYLES_FRAME_QEMU_LOG"


@unittest.skipUnless(shutil.which("cc"), "host C compiler required")
class StandardFrameTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="msstyles-standard-frame-")
        cls.binary = Path(cls.temp.name) / "standard-frame"
        subprocess.run([
            "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(MODEL),
            str(MODEL / "msstyles_resource.c"), str(MODEL / "theme_model.c"),
            str(PROBE), "-o", str(cls.binary),
        ], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    @unittest.skipUnless(os.environ.get(FIXTURE_ENV), "original standard fixture not specified")
    def test_aqua_private_frame_properties_are_absent(self):
        subprocess.run([str(self.binary), os.environ[FIXTURE_ENV]], check=True)

    @unittest.skipUnless(os.environ.get(LOG_ENV), "QEMU frame log not specified")
    def test_qemu_used_standard_frame_fallback(self):
        log = Path(os.environ[LOG_ENV]).read_text(encoding="latin1")
        marker = "nova-wm: theme frame metric HRESULTs 80070490 80070490 80070490 80070490"
        self.assertIn(marker, log)
        self.assertIn("nova-wm: frame metric apply status 00000000", log)


if __name__ == "__main__":
    unittest.main()
