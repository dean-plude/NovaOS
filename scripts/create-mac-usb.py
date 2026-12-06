#!/usr/bin/env python3
"""Refresh the kernel and EFI loader in a known bootable Mac USB image."""

import argparse
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
from uuid import UUID


ESP = UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b").bytes_le


def esp_offset(path):
    with path.open("rb") as stream:
        stream.seek(512)
        header = stream.read(512)
        if header[:8] != b"EFI PART":
            raise ValueError("the template must be a raw GPT image with 512-byte sectors")
        entries, count, size = struct.unpack_from("<QII", header, 72)
        if not (0 < count <= 4096 and 128 <= size <= 4096):
            raise ValueError("invalid GPT partition table")
        stream.seek(entries * 512)
        for _ in range(count):
            entry = stream.read(size)
            if len(entry) != size:
                break
            if entry[:16] == ESP:
                return struct.unpack_from("<Q", entry, 32)[0] * 512
    raise ValueError("the template has no EFI System Partition")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("live", "diagnostic"))
    parser.add_argument("template", type=Path, help="known bootable Mac GPT image with a reserved bootlog.txt")
    parser.add_argument("output", type=Path)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    args = parser.parse_args()
    if args.template.resolve() == args.output.resolve():
        parser.error("use a different output path to preserve the template")

    def mtools(tool, *items, **kwargs):
        return subprocess.run([tool, "-i", fat, *items], **kwargs)

    offset = esp_offset(args.template)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as temp:
        image = Path(temp) / "usb.img"
        shutil.copyfile(args.template, image)
        fat = f"{image}@@{offset}"
        for name in ("bootlog.txt", "loader.log"):
            mtools("mdir", f"::/EFI/NOVA/{name}", check=True, stdout=subprocess.DEVNULL)
        for src, dst in (("kernel_build/kernel.elf", "::/EFI/NOVA/kernel.elf"),
                         ("bootloader_build/bootx64.efi", "::/EFI/BOOT/BOOTX64.EFI")):
            mtools("mdel", dst, check=True)
            mtools("mcopy", str(args.build_dir / src), dst, check=True)

        for name in ("desklog.on", "basic.on", "trace.on", "skipfiles", "skip-nvlddmkm.on"):
            target = f"::/EFI/NOVA/{name}"
            if mtools("mdir", target, capture_output=True).returncode == 0:
                mtools("mdel", target, check=True)
        if args.mode == "diagnostic":
            marker = Path(temp) / "desklog.on"
            marker.touch()
            mtools("mcopy", str(marker), "::/EFI/NOVA/desklog.on", check=True)
        image.replace(args.output)
    print(args.output)


if __name__ == "__main__":
    main()
