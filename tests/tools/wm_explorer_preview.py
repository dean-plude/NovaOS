#!/usr/bin/env python3
"""Compare ordinary folder, photo and empty Explorer previews in NovaOS.

    python3 tests/tools/wm_explorer_preview.py legacy LEGACY.img build/preview-legacy
    python3 tests/tools/wm_explorer_preview.py ring3 RING3.img build/preview-ring3
    python3 tests/tools/wm_explorer_preview.py compare build/preview-legacy build/preview-ring3

Capture uses a boot snapshot and a fresh writable NovaOS data disk. The folder
and stock Sunset.png copy are created in the ordinary account's Documents.
"""

import argparse
from pathlib import Path
import re
import time

from PIL import ImageChops

from wm_scene import CLAIM, CLOCKS, RELEASE, RTC, VIEWPORTS, Nova, open_frame, serial_text, wait_serial

PHASES = ('folder', 'photo', 'empty')
LAYOUT = re.compile(r'\[EXPLORER\] C:\\Documents\\WMPreview: rows 1-2 of 2, scrolled 0 px; '
                    r'bars:; list (\d+),(\d+) 676x458')
ACK = re.compile(r'nova-wm: painted Explorer (folder|photo|empty) preview in Ring 3, scene (\d+)')
ROW = 28
SELECTION = (61, 74, 87)


def capture(image, output, ring3, scale):
    if not image.is_file():
        raise FileNotFoundError(image)
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    width, height = VIEWPORTS[scale]
    vga = ('-vga', 'none', '-device', f'VGA,vgamem_mb={8 * scale},xres={width},yres={height}')
    nova = Nova(str(image.resolve()), work=str(output), vga=vga, extra_args=RTC, boot_timeout=360)
    last_scene = -1

    def grab(phase, mark, row):
        nonlocal last_scene
        if ring3:
            def acknowledged(tail):
                return next((m for m in ACK.finditer(tail) if m[1] == phase and int(m[2]) > last_scene), None)

            tail = wait_serial(output, mark, f'{phase} Explorer preview ACK missing', acknowledged, 60)
            last_scene = int(acknowledged(tail)[2])
            print(f'PASS Explorer {phase} preview ACK, scene {last_scene}', flush=True)

        nova.move_to(0, 0)
        path = output / f'{phase}.png'
        deadline = time.monotonic() + 25
        while time.monotonic() < deadline:
            nova.shot(str(path))
            frame = open_frame(path, scale)
            state = [frame.getpixel(((x + 12) * scale, (y + i * ROW + ROW // 2) * scale)) == SELECTION
                     for i in range(2)]
            if state == [row == i for i in range(2)]:
                return
            time.sleep(.25)
        raise AssertionError(f'{phase}: expected Explorer selection was not visible')

    try:
        assert f'[GDI] {width}x{height} device, scale {scale}x' in serial_text(output)
        if ring3:
            wait_serial(output, 0, 'initial Ring 3 presenter missing', lambda t: any(
                int(m['scale']) == scale for m in CLAIM.finditer(t)), 60)
        for command in (r'cd C:\Documents', 'mkdir WMPreview', 'cd WMPreview', 'mkdir A-folder',
                        r'copy C:\Pictures\Sunset.png B-Sunset.png'):
            response, ok = nova.run(command, 30)
            assert ok, response
        assert '1 file(s) copied.' in response, response

        begin = len(serial_text(output))
        response, ok = nova.run(r'start C:\Documents\WMPreview', 35)
        assert ok, response
        tail = wait_serial(output, begin, 'fixture Explorer directory missing', LAYOUT.search, 30)
        x, y = map(int, LAYOUT.search(tail).groups())
        grab('folder', begin, 0)

        mark = len(serial_text(output))
        nova.click(x + 40, y + ROW + ROW // 2)
        grab('photo', mark, 1)

        mark = len(serial_text(output))
        nova.click(x + 40, y + 3 * ROW + ROW // 2)
        grab('empty', mark, None)
        if ring3:
            assert not RELEASE.search(serial_text(output)[begin:]), 'Explorer used native fallback in a tested phase'
        print(f'PASS ordinary previews at Explorer list origin ({x}, {y})', flush=True)
    finally:
        nova.close()


def compare(legacy, peer, scale):
    layouts = [LAYOUT.search(serial_text(d)) for d in (legacy, peer)]
    assert all(layouts) and layouts[0].groups() == layouts[1].groups(), 'Explorer layouts differ'
    x, y = map(int, layouts[0].groups())
    preview = tuple(v * scale for v in (x + 676, y - 28, x + 896, y + 300))
    matched = []
    for phase in PHASES:
        a, b = [open_frame(d / f'{phase}.png', scale) for d in (legacy, peer)]
        diff = ImageChops.difference(a, b)
        for clock in CLOCKS[scale]:
            diff.paste((0, 0, 0), clock)
        if box := diff.getbbox():
            diff.save(peer / f'{phase}-diff.png')
            raise AssertionError(f'{phase} RGB differs outside clock fields at {box}')
        matched.append(b.crop(preview))
        print(f'PASS Explorer {phase}: exact RGB outside clocks', flush=True)
    for a, b in zip(matched, matched[1:]):
        assert ImageChops.difference(a, b).getbbox(), 'preview pane did not change with selection'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('legacy', 'ring3', 'compare'))
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--scale', type=int, choices=VIEWPORTS, default=1)
    args = parser.parse_args()
    if args.action == 'compare':
        compare(args.source, args.output, args.scale)
    else:
        capture(args.source, args.output, args.action == 'ring3', args.scale)


if __name__ == '__main__':
    main()
