#!/usr/bin/env python3
"""Optional mixed-DPI two-head Ring 3 parity replay with NovaOS in QEMU."""

import argparse
from pathlib import Path
import re
import subprocess
import time

from PIL import Image, ImageChops

from wm_scene import Nova, RTC, serial_text, wait_serial


PRIMARY = 'screen.png'
SCREENS = {
    PRIMARY: ((1280, 800), (295, 225), (155, 65, 180)),
    'screen-2.png': ((2560, 1600), (590, 450), (45, 168, 92)),
}
CLOCKS = ((26, 63, 150, 86), (1183, 743, 1257, 757))
CLAIM = re.compile(r'\[WM SCENE\] Ring 3 presenter PID \d+ generation \d+ 2560x3200 scale 2')
COMPOSED = re.compile(r'nova-wm: composed 2 Win32 windows, (?:full|partial), scene \d+')
VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=16,xres=1280,yres=800')
SECONDARY = ('-device', 'secondary-vga,id=head2,vgamem_mb=16,xres=2560,yres=1600')


def checked_screen(out, name):
    dims, point, expected = SCREENS[name]
    with Image.open(out / name) as source:
        image = source.convert('RGB')
    if image.size != dims:
        raise AssertionError(f'{name} is {image.size}, expected {dims}')
    if image.getpixel(point) != expected:
        raise AssertionError(f'{name} has {image.getpixel(point)} at {point}, expected {expected}')
    return image


def capture(args):
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    source = Path(__file__).with_name('fixtures') / 'wm-multimon-client.c'
    binary = out / 'wmmulti.exe'
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(binary), '-luser32', '-lgdi32'], check=True)
    nova = Nova(str(args.image.resolve()), work=str(out), vga=VGA, extra_args=SECONDARY + RTC,
                puts=[(str(binary), r'C:\Tests\wmmulti.exe')], boot_timeout=360)
    try:
        start = len(serial_text(out))
        log, ok = nova.run(r'start C:\Tests\wmmulti.exe pair', 25)
        if not ok:
            raise RuntimeError(log)
        wait_serial(out, start, 'secondary modeset missing',
                    lambda text: 'WM monitors fixture ChangeDisplaySettingsEx: 0' in text)
        nova.qmp.key('alt', 'f4')
        wait_serial(out, start, 'expected both Win32 clients on their own heads',
                    lambda text: 'primary painted at 240,155' in text and 'secondary painted at 240,-645' in text)
        if args.presenter == 'ring3':
            def composed(text):
                claim = CLAIM.search(text)
                return claim and COMPOSED.search(text, claim.end())
            wait_serial(out, start, 'missing two-head Ring 3 ACK', composed, 60)
            print('Ring 3 acknowledged both Win32 clients on the unified 2× raster')
        elif CLAIM.search(serial_text(out)):
            raise AssertionError('legacy image unexpectedly used a Ring 3 presenter')
        nova.move_to(0, 0)
        time.sleep(1.5)
        nova.shot(str(out / PRIMARY))
        for name in SCREENS:
            checked_screen(out, name)
            print(f'{name}: matched mode and exact client RGB')
    finally:
        nova.close()


def compare(args):
    for name in SCREENS:
        diff = ImageChops.difference(checked_screen(args.legacy, name), checked_screen(args.ring3, name))
        if name == PRIMARY:
            for box in CLOCKS:
                diff.paste((0, 0, 0), box)
        if diff.getbbox():
            diff.save(args.ring3 / f'{name}-diff.png')
            raise AssertionError(f'{name}: mismatched RGB at {diff.getbbox()}')
        print(f'{name}: exact RGB outside the documented clock fields')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subcommands = parser.add_subparsers(dest='command', required=True)
    record = subcommands.add_parser('capture')
    record.add_argument('presenter', choices=('legacy', 'ring3'))
    record.add_argument('image', type=Path)
    record.add_argument('output', type=Path)
    check = subcommands.add_parser('compare')
    check.add_argument('legacy', type=Path)
    check.add_argument('ring3', type=Path)
    args = parser.parse_args()
    if args.command == 'capture':
        capture(args)
    else:
        compare(args)


if __name__ == '__main__':
    main()
