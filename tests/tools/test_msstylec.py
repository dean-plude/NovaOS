"""Host integration checks for the source-to-PE MSStyles authoring path."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("cc"), "host C compiler required")
class CompilerTests(unittest.TestCase):
    def test_aqua_build_is_deterministic_and_readable(self):
        with tempfile.TemporaryDirectory() as td:
            a, b = Path(td) / "a.msstyles", Path(td) / "b.msstyles"
            for output in (a, b):
                subprocess.run(["python3", str(ROOT / "tools/msstylec/msstylec.py"), "build",
                                str(ROOT / "themes/aqua/theme.json"), "-o", str(output),
                                "--variant", "dark", "--accent", "blue"], check=True,
                               capture_output=True, text=True)
            self.assertEqual(a.read_bytes(), b.read_bytes())
            self.assertEqual(a.read_bytes()[:2], b"MZ")
            cli = Path(td) / "msstyleinfo"
            model = ROOT / "userland/uxtheme"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(model),
                            str(model / "msstyles_resource.c"), str(model / "theme_model.c"),
                            str(ROOT / "userland/programs/msstyleinfo.c"), "-o", str(cli)], check=True)
            result = subprocess.run([str(cli), str(a), "DarkColor", "NormalSize"],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("classes=17", result.stdout)
            source = __import__("json").loads((ROOT / "themes/aqua/theme.json").read_text())
            self.assertEqual(source["classes"], [
                "documentation", "globals", "BUTTON", "WINDOW", "EDIT", "COMBOBOX",
                "LISTBOX", "SCROLLBAR", "PROGRESS", "TAB", "TOOLTIP", "TRACKBAR",
                "HEADER", "TOOLBAR", "LISTVIEW", "TREEVIEW", "STATUS",
            ])
            self.assertEqual(len([a for a in source["assets"] if "caption-" in a["path"]]), 44)

    def test_independent_source_builds(self):
        with tempfile.TemporaryDirectory() as td:
            out = Path(td) / "copper.msstyles"
            subprocess.run(["python3", str(ROOT / "tools/msstylec/msstylec.py"), "build",
                            str(ROOT / "themes/sample/theme.json"), "-o", str(out)], check=True,
                           capture_output=True, text=True)
            self.assertGreater(out.stat().st_size, 512)

    def test_extract_roundtrip_manifest(self):
        with tempfile.TemporaryDirectory() as td:
            binary, folder = Path(td) / "aqua.msstyles", Path(td) / "resources"
            subprocess.run(["python3", str(ROOT / "tools/msstylec/msstylec.py"), "build",
                            str(ROOT / "themes/aqua/theme.json"), "-o", str(binary)], check=True,
                           capture_output=True, text=True)
            subprocess.run(["python3", str(ROOT / "tools/msstylec/msstylec.py"), "extract",
                            str(binary), "-o", str(folder)], check=True, capture_output=True, text=True)
            import json
            manifest = json.loads((folder / "resources.json").read_text())
            self.assertEqual(manifest["format"], "luceos-msstyles-extract-v1")
            cmap = next(x for x in manifest["resources"] if x["type"] == "CMAP")
            self.assertTrue((folder / cmap["file"]).is_file())


if __name__ == "__main__":
    unittest.main()
