#!/usr/bin/env python3
"""Optional QEMU RGB parity for the native Calendar and Notepad painters.

Run capture for the legacy image and the image with NOVA_WM_SCENE_TEST enabled,
then compare the corresponding capture directories. Use the same desktop
settings in both images. The usual novarun QEMU and OVMF setup is required.
"""

import argparse
from pathlib import Path
import re
import time

from PIL import ImageChops

from wm_scene import Nova, RTC, diff_rgb, open_frame, serial_text, wait_serial


VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
TEXT = 'nova ring three\nviewport parity'
PHASES = {'calendar': ('initial', 'next-month'), 'notepad': ('empty', 'typed', 'selected')}


def calendar_panel(image):
    """Find the exact 230-pixel solid panel with its uninterrupted left margin."""
    color = (32, 32, 32)
    pixels = image.load()
    for y in range(60, 650, 5):
        x = 5
        while x < image.width - 5:
            if pixels[x, y] != color:
                x += 1
                continue
            end = x + 1
            while end < image.width and pixels[end, y] == color:
                end += 1
            if end - x == 230:
                top = y
                while top > 0 and pixels[x + 2, top - 1] == pixels[end - 2, top - 1] == color:
                    top -= 1
                if all(pixels[x + 2, row] == color for row in range(top, top + 400)):
                    return x, top
            x = end
    raise AssertionError('Calendar panel missing')


def capture(args):
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    nova = Nova(str(args.image.resolve()), work=str(out), vga=VGA, extra_args=RTC, boot_timeout=360)

    def frame(phase, marker, start):
        if args.presenter == 'ring3':
            wait_serial(out, start, f'{phase}: missing Ring 3 paint ACK', re.compile(marker).search, 60)
        time.sleep(1.2)
        nova.shot(str(out / f'{phase}.png'))

    try:
        nova.qmp.key('alt', 'f4')
        time.sleep(0.6)
        nova.qmp.key('meta_l')
        time.sleep(0.6)
        mark = len(serial_text(out))
        nova.qmp.type(args.app + '\n')
        nova.move_to(0, 0)
        if args.app == 'calendar':
            frame('initial', r'painted Calendar in Ring 3, 2026-11, scene \d+', mark)
            mark = len(serial_text(out))
            nova.qmp.key('right')
            frame('next-month', r'painted Calendar in Ring 3, 2026-12, scene \d+', mark)
            before, after = (open_frame(out / f'{name}.png', 1) for name in PHASES[args.app])
            x, y = calendar_panel(before)
            grid = (x + 230, y, x + 620, y + 418)
            if not ImageChops.difference(before.crop(grid), after.crop(grid)).getbbox():
                raise AssertionError('Calendar month navigation did not change the grid')
        else:
            marker = 'painted Notepad in Ring 3, 1 windows, {} viewport bytes, scene '
            frame('empty', marker.format(0) + r'\d+', mark)
            mark = len(serial_text(out))
            nova.qmp.type(TEXT)
            frame('typed', marker.format(len(TEXT)) + r'\d+', mark)
            mark = len(serial_text(out))
            nova.qmp.key('ctrl', 'a')
            frame('selected', marker.format(len(TEXT)) + r'\d+', mark)
            scenes = [open_frame(out / f'{name}.png', 1) for name in PHASES[args.app]]
            for before, after in zip(scenes, scenes[1:]):
                if not diff_rgb(before, after, 1).getbbox():
                    raise AssertionError('Notepad edit or selection did not change the frame')
    finally:
        nova.close()


def compare(args):
    for phase in PHASES[args.app]:
        legacy, ring3 = (open_frame(path / f'{phase}.png', 1) for path in (args.legacy, args.ring3))
        diff = diff_rgb(legacy, ring3, 1)
        if args.app == 'calendar':
            x, y = calendar_panel(legacy)
            if calendar_panel(ring3) != (x, y):
                raise AssertionError(f'{phase}: Calendar panel moved')
            # The large clock in the Calendar client has its own changing minutes.
            diff.paste((0, 0, 0), (x + 24, y + 28, x + 195, y + 64))
        if diff.getbbox():
            diff.save(args.ring3 / f'{phase}-diff.png')
            raise AssertionError(f'{phase}: RGB differs outside the clock fields at {diff.getbbox()}')
        print(f'{phase}: exact RGB outside the clock fields')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest='command', required=True)
    record = modes.add_parser('capture')
    record.add_argument('app', choices=PHASES)
    record.add_argument('presenter', choices=('legacy', 'ring3'))
    record.add_argument('image', type=Path)
    record.add_argument('output', type=Path)
    check = modes.add_parser('compare')
    check.add_argument('app', choices=PHASES)
    check.add_argument('legacy', type=Path)
    check.add_argument('ring3', type=Path)
    args = parser.parse_args()
    if args.command == 'capture':
        capture(args)
    else:
        compare(args)


if __name__ == '__main__':
    main()
