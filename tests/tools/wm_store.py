#!/usr/bin/env python3
"""Replay App Store category and scrollbar input and compare client pixels."""

import argparse
from pathlib import Path
import re
import time

VIEW = re.compile(r'\[STORE\] view: ([^:\n]+): scrolled (\d+) of (\d+) px, page (\d+); '
                  r'bar:([a-z ]*); list (-?\d+),(-?\d+) (\d+)x(\d+)')
PEER = re.compile(r'nova-wm: painted App Store (.+?) in Ring 3, scroll (\d+), (\d+) rows, scene (\d+)')
PHASES = ('all', 'page-down', 'down-arrow', 'internet', 'installed')
VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')


def capture(args):
    from PIL import Image
    from wm_scene import Nova, RTC, active_claim, serial_text, wait_serial

    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    nova = Nova(str(args.image.resolve()), work=str(output), vga=VGA, extra_args=RTC, boot_timeout=360, net=False)

    def view(start, category, position):
        def match(text):
            return next((item for item in VIEW.finditer(text)
                         if item[1] == category and int(item[2]) == position), None)
        tail = wait_serial(output, start, f'{category} did not scroll to {position}', match, 45)
        return match(tail)

    def shot(name, start, category, position):
        item = view(start, category, position)
        if args.presenter == 'ring3':
            wait_serial(output, start, f'no Ring 3 ACK for {category} at {position}',
                        lambda tail: any(ack[1] == category and int(ack[2]) == position
                                         for ack in PEER.finditer(tail)), 45)
        # Convert the native list coordinates to the full client rectangle.
        x, y, width, height = map(int, item.groups()[5:9])
        bar = 17 if 'vertical' in item[5] else 0
        box = (x - 180, y - 56, x + width + bar, y + height)
        nova.move_to(0, 0)
        full = output / f'{name}.png'
        if name == 'updates':
            wait_serial(output, start, 'offline update did not settle', re.compile(r'\[UPDATE\] Failed:').search, 30)
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                nova.shot(str(full))
                with Image.open(full) as image:
                    colors = image.convert('RGB').crop(box).getcolors(maxcolors=width * height + 320000)
                if colors and any(rgb == (255, 138, 128) for _, rgb in colors):
                    break
                time.sleep(.3)
            else:
                raise AssertionError('offline update error was not rendered')
        else:
            nova.shot(str(full))
        if bool(active_claim(serial_text(output))) != (args.presenter == 'ring3'):
            raise AssertionError(f'{name}: unexpected active presenter at capture')
        with Image.open(full) as image:
            image.convert('RGB').crop(box).save(output / f'{name}-client.png')
        print(f'{name}: {category}, scroll {position}, client {box}', flush=True)
        return item

    try:
        mark = len(serial_text(output))
        nova.qmp.type('store open\n')
        item = shot('all', mark, 'All apps', 0)
        maximum, page = int(item[3]), int(item[4])
        if page < 84 or maximum <= 0 or 'vertical' not in item[5]:
            raise AssertionError('all-apps list did not require its vertical scrollbar')

        mark = len(serial_text(output))
        nova.qmp.key('pgdn')
        shot('page-down', mark, 'All apps', min(page, maximum))
        mark = len(serial_text(output))
        nova.qmp.key('home')
        view(mark, 'All apps', 0)

        x, y, width, height = map(int, item.groups()[5:9])
        mark = len(serial_text(output))
        nova.click(x + width + 8, y + height - 8)
        shot('down-arrow', mark, 'All apps', min(84, maximum))

        for name, category, index in (('internet', 'Internet', 2), ('installed', 'Installed', 8)):
            mark = len(serial_text(output))
            nova.click(x - 180 + 44, y + index * 36 + 16)
            shot(name, mark, category, 0)
        if args.updates:
            mark = len(serial_text(output))
            nova.click(x - 180 + 44, y + 9 * 36 + 16)
            shot('updates', mark, 'Updates', 0)
        nova.qmp.key('esc')
    finally:
        nova.close()


def compare(legacy, ring3, updates):
    from PIL import Image, ImageChops

    phases = (*PHASES, 'updates') if updates else PHASES
    for name in phases:
        with Image.open(legacy / f'{name}-client.png') as before, Image.open(ring3 / f'{name}-client.png') as after:
            if before.size != after.size or ImageChops.difference(before, after).getbbox():
                raise AssertionError(f'{name}: Store client pixels differ')
        print(f'{name}: exact Store client pixels', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    run = commands.add_parser('capture')
    run.add_argument('presenter', choices=('legacy', 'ring3'))
    run.add_argument('image', type=Path)
    run.add_argument('output', type=Path)
    run.add_argument('--updates', action='store_true', help='also acknowledge the live Updates page')
    check = commands.add_parser('compare')
    check.add_argument('legacy', type=Path)
    check.add_argument('ring3', type=Path)
    check.add_argument('--updates', action='store_true', help='compare the settled offline Updater status')
    args = parser.parse_args()
    if args.command == 'capture':
        capture(args)
    else:
        compare(args.legacy, args.ring3, args.updates)


if __name__ == '__main__':
    main()
