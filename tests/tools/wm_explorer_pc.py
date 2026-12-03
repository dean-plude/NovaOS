#!/usr/bin/env python3
"""Verify Win+E, Ring 3 This PC replay and the native drive preview in NovaOS.

    python3 tests/tools/wm_explorer_pc.py legacy LEGACY.img build/explorer-pc-legacy
    python3 tests/tools/wm_explorer_pc.py ring3 RING3.img build/explorer-pc-ring3
    python3 tests/tools/wm_explorer_pc.py compare build/explorer-pc-legacy build/explorer-pc-ring3

Run on macOS with QEMU, OVMF, Pillow and mkfs.fat. The guest is NovaOS.
Both captures attach the same immutable FAT fixture and use disposable C:
data disks. Only the time fields and the C: live RAM-free reading may vary.
Use --selected-ring3 on the Ring 3 capture for builds that replay the selected
drive preview. By default the selected view must leave replay and draw natively.
"""

import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import time

from PIL import ImageChops

from wm_scene import CLAIM, CLOCKS, RELEASE, RTC, VIEWPORTS, Nova, open_frame, serial_text, wait_serial

LAYOUT = re.compile(r'\[EXPLORER\] This PC: rows 1-(\d+) of (\d+), scrolled 0 px; '
                    r'bars:; list (\d+),(\d+) (\d+)x(\d+)')
EXPLORER_ACK = re.compile(r'nova-wm: painted Explorer in Ring 3, (\d+) rows, scene (\d+)')
PREVIEW_ACK = re.compile(r'nova-wm: painted Explorer (drive|empty) preview in Ring 3, scene (\d+)')
DRIVE = re.compile(r'\[DRIVES\] ([D-Z]): is FAT32 volume "PARITYDISK"')
PHASES = ('initial-selected', 'unselected', 'selected')
CLIENT = (1080, 560)
SIDEBAR = 184
TOOLBAR_AND_HEADER = 76
PREVIEW = 220
STATUS = 26
ROW = 28
FREE_COLUMN_OFFSET = 250
SELECTION = (61, 74, 87)


def read_view(output, start=0):
    tail = wait_serial(output, start, 'Win+E did not open a default This PC view', LAYOUT.search, 45)
    first, count, x, y, width, height = map(int, LAYOUT.search(tail).groups())
    assert first == count and count == 2, f'expected C: plus the fixed volume, got {count} drives'
    assert (width + SIDEBAR + PREVIEW, height + TOOLBAR_AND_HEADER + STATUS) == CLIENT, (
        f'expected default Aurora Explorer, got list {width}×{height}')
    return x, y, width, height


def create_external_volume(path):
    with path.open('wb') as sink:
        sink.truncate(64 * 1024 * 1024)
    subprocess.run(['mkfs.fat', '--invariant', '-F', '32', '-i', '68431A27', '-n', 'PARITYDISK', str(path)],
                   check=True, stdout=subprocess.DEVNULL)


def capture(image, output, ring3, scale, selected_ring3=False):
    if not image.is_file():
        raise FileNotFoundError(image)
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    volume = output / 'external.img'
    create_external_volume(volume)
    width, height = VIEWPORTS[scale]
    vga = ('-vga', 'none', '-device', f'VGA,vgamem_mb={8 * scale},xres={width},yres={height}')
    storage = ('-device', 'qemu-xhci,id=xhci', '-drive',
               f'if=none,id=fatdrive,format=raw,readonly=on,file={volume}',
               '-device', 'usb-storage,drive=fatdrive,bus=xhci.0')
    nova = Nova(str(image.resolve()), work=str(output), vga=vga, extra_args=(*RTC, *storage), boot_timeout=360)

    def grab(phase, x, y):
        selected = phase != 'unselected'
        nova.move_to(0, 0)
        path = output / f'{phase}.png'
        deadline = time.monotonic() + 25
        while time.monotonic() < deadline:
            nova.shot(str(path))
            screenshot = open_frame(path, scale)
            rgb = screenshot.getpixel(((x + 12) * scale, (y + ROW // 2) * scale))
            if (rgb == SELECTION) == selected:
                return
            time.sleep(.25)
        raise AssertionError(f'{phase}: expected selection state was not visible')

    last_preview_scene = -1

    def wait_preview(mark, mode):
        nonlocal last_preview_scene

        def acknowledged(tail):
            return next((event for event in PREVIEW_ACK.finditer(tail)
                         if event[1] == mode and int(event[2]) > last_preview_scene), None)

        tail = wait_serial(output, mark, f'{mode} preview Ring 3 ACK missing', acknowledged, 60)
        scene = int(acknowledged(tail)[2])
        assert not RELEASE.search(tail), f'{mode} preview deferred to native'
        last_preview_scene = scene
        print(f'PASS {mode} preview Ring 3 paint ACK for scene {scene}', flush=True)

    try:
        assert f'[GDI] {width}x{height} device, scale {scale}x' in serial_text(output)
        tail = wait_serial(output, 0, 'fixture FAT volume did not mount', DRIVE.search, 45)
        print(f'PASS External volume {DRIVE.search(tail)[1]}: PARITYDISK', flush=True)
        nova.qmp.key('alt', 'f4')  # Close the bootstrap Terminal before opening Explorer.
        if ring3:
            wait_serial(output, 0, 'initial Ring 3 presenter missing', lambda t: any(
                int(m['scale']) == scale for m in CLAIM.finditer(t)), 60)
        else:
            assert not CLAIM.search(serial_text(output)), 'baseline unexpectedly has a Ring 3 presenter'
        time.sleep(.65)

        mark = len(serial_text(output))
        begin = mark
        nova.qmp.key('meta_l', 'e')
        x, y, list_w, _ = read_view(output, mark)
        if selected_ring3:
            wait_preview(mark, 'drive')
        elif ring3:
            wait_serial(output, mark, 'initial selected C: preview did not defer to native', RELEASE.search, 45)
        grab('initial-selected', x, y)
        print('PASS Win+E opened This PC with the selected C: preview', flush=True)

        mark = len(serial_text(output))
        nova.click(x + list_w // 3, y + 3 * ROW + ROW // 2)
        if selected_ring3:
            wait_preview(mark, 'empty')
        elif ring3:
            tail = wait_serial(output, mark, 'unselected This PC peer ACK missing', EXPLORER_ACK.search, 60)
            ack = EXPLORER_ACK.search(tail)
            assert int(ack[1]) == 2, f'peer painted {ack[1]} rows, expected two'
            print(f'PASS This PC Ring 3 paint ACK for scene {ack[2]}', flush=True)
        grab('unselected', x, y)

        mark = len(serial_text(output))
        nova.click(x + 50, y + ROW // 2)
        if selected_ring3:
            wait_preview(mark, 'drive')
        elif ring3:
            wait_serial(output, mark, 'selected C: preview did not defer to native', RELEASE.search, 45)
        grab('selected', x, y)
        if selected_ring3:
            assert not RELEASE.search(serial_text(output)[begin:]), 'unexpected native release during Explorer replay'
            print('PASS C: selection restored the Ring 3 preview', flush=True)
        else:
            print('PASS C: selection restored the native preview', flush=True)
    finally:
        nova.close()


def capture_layout(directory):
    match = LAYOUT.search(serial_text(directory))
    if not match:
        raise AssertionError(f'missing This PC layout in {directory}')
    return tuple(map(int, match.groups()[2:]))


def volume_digest(directory):
    digest = hashlib.sha256()
    with (directory / 'external.img').open('rb') as image:
        for chunk in iter(lambda: image.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.digest()


def compare(legacy, ring3, scale):
    assert volume_digest(legacy) == volume_digest(ring3), 'external FAT fixtures differ'
    x, y, width, _ = capture_layout(legacy)
    assert capture_layout(legacy) == capture_layout(ring3), 'default Explorer placements differ'

    # Exact first-row "Free space" text cell. At 2 GiB of guest RAM its
    # rendered reading is shorter than 64 logical pixels at both scales.
    # This excludes the column header, total size and every external row.
    text_x = x + width - FREE_COLUMN_OFFSET
    ram = tuple(v * scale for v in (text_x - 1, y + 5, text_x + 64, y + 23))

    def frame(directory, phase):
        return open_frame(directory / f'{phase}.png', scale)

    for phase in PHASES:
        a, b = (frame(d, phase) for d in (legacy, ring3))
        diff = ImageChops.difference(a, b)
        for box in (ram, *CLOCKS[scale]):
            diff.paste((0, 0, 0), box)
        if box := diff.getbbox():
            diff.save(ring3 / f'{phase}-diff.png')
            raise AssertionError(f'{phase} RGB differs outside RAM text and clocks at {box}')
        print(f'PASS {phase}: exact full-frame RGB outside C: RAM text and clocks', flush=True)

    # The preview must change along with the selected drive, and restore
    # when selected again. Its pixels are outside every comparison mask.
    preview = tuple(v * scale for v in (x + width, y - 28, x + width + PREVIEW, y + 350))
    for directory in (legacy, ring3):
        before, empty, restored = (frame(directory, phase).crop(preview) for phase in PHASES)
        assert ImageChops.difference(before, empty).getbbox(), 'preview did not change after deselection'
        assert not ImageChops.difference(before, restored).getbbox(), 'selected preview did not return'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('legacy', 'ring3', 'compare'))
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--scale', type=int, choices=VIEWPORTS, default=1)
    parser.add_argument('--selected-ring3', action='store_true', help='require Ring 3 drive preview ACKs')
    args = parser.parse_args()
    if args.selected_ring3 and args.action != 'ring3':
        parser.error('--selected-ring3 applies only to the Ring 3 capture')
    if args.action == 'compare':
        compare(args.source, args.output, args.scale)
    else:
        capture(args.source, args.output, args.action == 'ring3', args.scale, args.selected_ring3)


if __name__ == '__main__':
    main()
