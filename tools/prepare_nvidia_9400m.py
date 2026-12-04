#!/usr/bin/env python3
"""Prepare the NVIDIA 342.01 INF package carried by the installation media."""

import argparse
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import zipfile


ROOT = Path(__file__).resolve().parents[1]
DOWNLOAD = ("https://us.download.nvidia.com/Windows/342.01/"
            "342.01-notebook-win8-win7-64bit-international.exe")
SHA256 = "8b27b32756824f58652523ef7b28ff3bc07765ad3129cf76429c777bd6c81c9d"
DEST = ROOT / "userland/files/Third-Party/Drivers/nvidia-342.01-9400m-inf.zip"


def main():
    parser = argparse.ArgumentParser(description=__doc__, epilog=f"Download the original package from {DOWNLOAD}")
    parser.add_argument("installer", type=Path)
    args = parser.parse_args()
    seven_zip = shutil.which("7zz") or shutil.which("7z")
    if not seven_zip:
        parser.error("7-Zip (7zz or 7z) is required")
    with args.installer.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != SHA256:
            parser.error("the installer does not match the NVIDIA 342.01 Windows 7/8 x64 download")

    DEST.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=DEST.parent) as temp:
        work = Path(temp)
        source = work / "Display.Driver"
        subprocess.run([seven_zip, "x", f"-o{work}", str(args.installer.resolve()), "Display.Driver/*"],
                       check=True, stdout=subprocess.DEVNULL)
        inf = (source / "nvaoi.inf").read_text(encoding="cp1252")
        entries = inf.split("[SourceDisksFiles]", 1)[1].split("[ControlFlags]", 1)[0]
        names = ["nvaoi.inf", "NV_DISP.CAT"] + re.findall(r"^\s*([^;\s][^=]*?)\s*=\s*1\s*$", entries, re.M)
        files = {path.name.lower(): path for path in source.iterdir() if path.is_file()}
        expanded = work / "expanded"
        expanded.mkdir()
        packed = work / DEST.name
        with zipfile.ZipFile(packed, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
            for name in names:
                file = files.get(name.lower())
                if file is None:
                    compressed = files[name.lower()[:-1] + "_"]
                    subprocess.run([seven_zip, "x", f"-o{expanded}", str(compressed)],
                                   check=True, stdout=subprocess.DEVNULL)
                    file = next(path for path in expanded.iterdir() if path.name.lower() == name.lower())
                archive.write(file, f"Display.Driver/{name}")
        packed.replace(DEST)
    print(DEST)


if __name__ == "__main__":
    main()
