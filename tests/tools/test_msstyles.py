"""Host coverage for the resource-only modern visual-style model."""

from pathlib import Path
import os
import re
import shutil
import shlex
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
MODEL = ROOT / "userland/uxtheme"


def align(data, boundary):
    return data + bytes(-len(data) % boundary)


def utf16(text):
    return text.encode("utf-16le")


def resource_pe(resources, pe64=True):
    """Write a one-section PE resource tree with neutral-language leaves."""
    section_rva, section_start = 0x1000, 0x200
    tree = bytearray()

    def append(data, alignment=4):
        tree.extend(bytes(-len(tree) % alignment))
        offset = len(tree)
        tree.extend(data)
        return offset

    def directory(entries, depth):
        keys = sorted(entries, key=lambda x: (isinstance(x, int), x))
        named = sum(isinstance(x, str) for x in keys)
        offset = append(struct.pack("<IIHHHH", 0, 0, 0, 0, named, len(keys) - named)
                        + bytes(len(keys) * 8))
        for index, key in enumerate(keys):
            if isinstance(key, str):
                encoded = utf16(key)
                key_id = 0x80000000 | append(struct.pack("<H", len(encoded) // 2) + encoded, 2)
            else:
                key_id = key
            if depth == 2:
                payload = entries[key]
                payload_rva = section_rva + append(payload)
                child = append(struct.pack("<4I", payload_rva, len(payload), 0, 0))
            else:
                child = 0x80000000 | directory(entries[key], depth + 1)
            struct.pack_into("<II", tree, offset + 16 + 8 * index, key_id, child)
        return offset

    directory({t: {n: {0: payload} for n, payload in names.items()}
               for t, names in resources.items()}, 0)
    header = bytearray(section_start)
    header[:2] = b"MZ"
    struct.pack_into("<I", header, 0x3c, 0x80)
    optional_size = 240 if pe64 else 224
    struct.pack_into("<4sHHIIIHH", header, 0x80, b"PE\0\0", 0x8664 if pe64 else 0x14c,
                     1, 0, 0, 0, optional_size, 0x2000)
    optional = 0x98
    struct.pack_into("<H", header, optional, 0x20b if pe64 else 0x10b)
    dirs = optional + (112 if pe64 else 96)
    struct.pack_into("<I", header, dirs - 4, 16)
    struct.pack_into("<II", header, dirs + 16, section_rva, len(tree))
    section = optional + optional_size
    struct.pack_into("<8sIIII", header, section, b".rsrc", len(tree), section_rva,
                     len(tree), section_start)
    return bytes(header + tree)


def properties(records):
    out = b""
    for cls, part, state, prop, kind, value in records:
        payload = struct.pack("<I", value) if isinstance(value, int) else value
        resource_id = 0
        if isinstance(value, tuple):
            resource_id, size = value
            payload = b""
        else:
            size = len(payload)
        out += struct.pack("<8I", prop, kind, cls, part, state, resource_id, 0, size)
        out += align(payload, 8)
    return out


def resources(primary_color=0x332211):
    def variant(name, size, color):
        result = b""
        for text in (name, size, color):
            value = utf16(text) + b"\0\0"
            result += align(struct.pack("<I", len(value) // 2) + value, 4)
        return result

    def records(color):
        return properties([
            (2, 1, 0, 3601, 205, struct.pack("<iiii", 2, 3, 4, 5)),
            (2, 1, 1, 3803, 204, color),
            (3, 0, 0, 3803, 204, 0x111111),
            (3, 1, 0, 3001, 206, (100, 16)),
            (3, 1, 0, 3803, 204, 0x222222),
            # Old LuceOS packs use a scalar TMT_SIZE for GetThemeMetric;
            # current packs may carry the native two-dimensional SIZE.
            (4, 1, 1, 32515, 207, 12),
            (4, 1, 1, 207, 207, struct.pack("<ii", 24, 16)),
            (4, 1, 2, 3803, 204, 0x445566),
        ])

    return {
        "BCMAP": {"BCMAP": struct.pack("<Iiiii", 4, -1, -1, 1, 2)},
        "CMAP": {"CMAP": b"".join(align(utf16(name) + b"\0\0", 8)
                                   for name in ("documentation", "globals", "Base", "Panel", "App::Panel"))},
        "IMAGE": {100: b"synthetic-image"},
        "PACKTHEM_VERSION": {1: struct.pack("<H", 4)},
        "RMAP": {"RMAP": properties([(1, 0, 0, 3805, 204, 0x102030)])},
        "VARIANT": {"FIRST": records(primary_color), "SECOND": records(0x776655)},
        "VMAP": {"VMAP": variant("First", "NormalSize", "NormalColor")
                 + variant("Second", "LargeSize", "OtherColor")},
        6: {1: b"\0\0" + struct.pack("<H", 4) + utf16("Test") + bytes(14 * 2)},
    }


@unittest.skipUnless(shutil.which("cc"), "host C compiler required")
class MsStylesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        working = tempfile.TemporaryDirectory()
        cls.addClassCleanup(working.cleanup)
        cls.workdir = Path(working.name)
        cls.cli = cls.workdir / "msstyleinfo"
        cls.probe = cls.workdir / "msstyles_probe"
        common = shlex.split(os.environ.get("CC", "cc")) + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(MODEL),
                  str(MODEL / "msstyles_resource.c"), str(MODEL / "theme_model.c")]
        subprocess.run(common + [str(ROOT / "userland/programs/msstyleinfo.c"), "-o", str(cls.cli)],
                       check=True)
        subprocess.run(common + [str(ROOT / "tests/host/msstyles_model.c"), "-o", str(cls.probe)],
                       check=True)

    def invoke(self, contents, *args, executable=None):
        path = self.workdir / "synthetic.msstyles"
        path.write_bytes(contents)
        return subprocess.run([executable or self.cli, path, *args], capture_output=True, text=True)

    def test_variant_and_resource_inventory(self):
        for pe64 in (False, True):
            with self.subTest(pe64=pe64):
                data = resource_pe(resources(), pe64=pe64)
                result = self.invoke(data, "-ignored-color")
                self.assertEqual(result.returncode, 2)
                self.assertIn("variant not found", result.stderr)
                result = self.invoke(data, "othercolor", "largesize")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("size=LargeSize color=OtherColor", result.stdout)
                self.assertIn("resources=9 classes=5 rmap=1 variant=8", result.stdout)
                self.assertTrue(result.stdout.startswith("PE32+" if pe64 else "PE32 "))

    def test_resolution_uses_selected_variant_and_bytes(self):
        for color in (0x332211, 0x123456):
            data = resource_pe(resources(color))
            result = self.invoke(data, hex(color), executable=self.probe)
            self.assertEqual(result.returncode, 0, result.stderr)

    def test_malformed_input_is_rejected(self):
        bad_version = resources()
        bad_version["PACKTHEM_VERSION"][1] = struct.pack("<H", 3)
        cycle = resources()
        cycle["BCMAP"]["BCMAP"] = struct.pack("<Iiiii", 4, -1, -1, 3, 2)
        bad_variant = resources()
        bad_variant["VMAP"]["VMAP"] = b"\xff\xff\xff\xff"
        bad_class = resources()
        bad_class["CMAP"]["CMAP"] = b"A\0" * 4
        bad_record = resources()
        bad_record["VARIANT"]["FIRST"] = bad_record["VARIANT"]["FIRST"][:-8]
        bad_tree = bytearray(resource_pe(resources()))
        struct.pack_into("<HH", bad_tree, 0x200 + 12, 0xffff, 0xffff)
        cycle_tree = bytearray(resource_pe(resources()))
        struct.pack_into("<I", cycle_tree, 0x200 + 16 + 4, 0x80000000)
        cases = {
            "oversized directory counts": (bad_tree, "invalid PE resource data"),
            "resource tree cycle": (cycle_tree, "invalid PE resource data"),
            "legacy": (resource_pe(bad_version), "unsupported PACKTHEM_VERSION"),
            "inheritance cycle": (resource_pe(cycle), "invalid BCMAP"),
            "bad variant length": (resource_pe(bad_variant), "invalid VMAP"),
            "missing class terminator": (resource_pe(bad_class), "invalid CMAP"),
            "truncated property record": (resource_pe(bad_record), "invalid property records"),
            "truncated PE": (resource_pe(resources())[:-1], "invalid PE resource data"),
        }
        for case, (data, error) in cases.items():
            with self.subTest(case=case):
                result = self.invoke(data)
                self.assertEqual(result.returncode, 2)
                self.assertIn(error, result.stderr)

    def test_removed_asset_reference_remains_fallback_eligible(self):
        source = resources()
        del source["IMAGE"]
        result = self.invoke(resource_pe(source))
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_legacy_and_native_size_payloads_are_accepted(self):
        result = self.invoke(resource_pe(resources()))
        self.assertEqual(result.returncode, 0, result.stderr)

    @unittest.skipUnless(os.environ.get("NOVA_MSSTYLES_FIXTURE"), "local fixture not specified")
    def test_local_fixture(self):
        result = subprocess.run([self.cli, os.environ["NOVA_MSSTYLES_FIXTURE"]],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        inventory = re.search(r"resources=(\d+) classes=(\d+) rmap=(\d+) variant=(\d+)", result.stdout)
        self.assertIsNotNone(inventory, result.stdout)
        self.assertTrue(all(int(count) > 0 for count in inventory.groups()), result.stdout)


if __name__ == "__main__":
    unittest.main()
