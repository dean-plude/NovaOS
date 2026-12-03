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
SHELL_CAPTURES = ('home', 'search')
SCREENS = {
    PRIMARY: ((1280, 800), (295, 225), (155, 65, 180)),
    'screen-2.png': ((2560, 1600), (590, 450), (45, 168, 92)),
}
CLOCKS = ((26, 63, 150, 86), (1183, 743, 1257, 757))
CLAIM = re.compile(r'\[WM SCENE\] Ring 3 presenter PID \d+ generation \d+ (?:2560x3200|5120x1600) scale 2')
COMPOSED = re.compile(r'nova-wm: composed 2 Win32 windows, (?:full|partial), scene \d+')
NATIVE_COMPOSED = re.compile(r'nova-wm: composed (?:[4-9]|[1-9]\d+) USER surfaces in Ring 3')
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
    layout = 'pair-left' if args.left else 'pair'
    native = args.presenter == 'native'
    flags = [f'-DNOVA_NATIVE_SHELL_REPLAY="{layout}"', '-mwindows'] if native else []
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    *flags, str(source), '-o', str(binary), '-luser32', '-lgdi32'], check=True)
    destination = r'C:\Desktop\wmmulti.exe' if native else r'C:\Tests\wmmulti.exe'
    nova = Nova(str(args.image.resolve()), work=str(out), vga=VGA, extra_args=SECONDARY + RTC,
                puts=[(str(binary), destination)], boot_timeout=360, open_terminal=not native)
    try:
        if native:
            ready = re.compile(r'nova-wm: composed (?:[2-9]|[1-9]\d+) USER surfaces in Ring 3')
            wait_serial(out, 0, 'Explorer desktop surfaces were not presented', ready.search, 90)
        start = len(serial_text(out))
        if native:
            # First compact-layout desktop file, published through Explorer.
            nova.move_to(228, 199)
            for _ in range(2):
                nova.hmp('mouse_button 1')
                time.sleep(.05)
                nova.hmp('mouse_button 0')
                time.sleep(.1)
        else:
            log, ok = nova.run(fr'start C:\Tests\wmmulti.exe {layout}', 25)
            if not ok:
                raise RuntimeError(log)
        wait_serial(out, start, 'secondary modeset missing',
                    lambda text: 'WM monitors fixture ChangeDisplaySettingsEx: 0' in text)
        if not native:
            nova.qmp.key('alt', 'f4')
        head = 'secondary-left painted at -1040,155' if args.left else 'secondary painted at 240,-645'
        wait_serial(out, start, 'expected both Win32 clients on their own heads',
                    lambda text: 'primary painted at 240,155' in text and head in text)
        if args.presenter in ('ring3', 'native'):
            def composed(text):
                extent = '5120x1600' if args.left else '2560x3200'
                marker = NATIVE_COMPOSED if native else COMPOSED
                return any(extent in claim.group() and marker.search(text, claim.end())
                           for claim in CLAIM.finditer(text))
            wait_serial(out, start, 'missing two-head Ring 3 ACK', composed, 60)
            print('Ring 3 acknowledged both Win32 clients on the unified 2× raster')
        elif CLAIM.search(serial_text(out)):
            raise AssertionError('legacy image unexpectedly used a Ring 3 presenter')
        nova.move_to(0, 0)
        time.sleep(1.5)
        nova.shot(str(out / PRIMARY))
        for name in SCREENS:
            frame = checked_screen(out, name)
            if native and frame.crop((10, 10, 20, 20)).getbbox() is None:
                raise AssertionError(f'{name}: no desktop wallpaper behind the Win32 client')
            print(f'{name}: matched mode and visible Win32 client')
        if args.shell:
            for name, key, text in (
                ('home', lambda: nova.qmp.key('meta_l'), 'Start Home'),
                ('search', lambda: nova.qmp.type('notepad'), 'Start search'),
            ):
                mark = len(serial_text(out))
                key()
                if args.presenter == 'ring3':
                    ack = re.compile(rf'painted {text} in Ring 3, scene \d+').search
                    wait_serial(out, mark, f'no Ring 3 ACK for {text} on the primary head', ack, 60)
                time.sleep(1.5)
                nova.shot(str(out / f'{name}.png'))
                print(f'{name}: captured both heads with {text} on the primary')
    finally:
        nova.close()


def compare(args):
    for name in SCREENS:
        diff = ImageChops.difference(checked_screen(args.legacy, name), checked_screen(args.ring3, name))
        check_diff(diff, args.ring3, name, name == PRIMARY)
    if args.shell:
        for capture in SHELL_CAPTURES:
            for head, suffix in enumerate(('', '-2')):
                name = f'{capture}{suffix}.png'
                with Image.open(args.legacy / name) as a, Image.open(args.ring3 / name) as b:
                    diff = ImageChops.difference(a.convert('RGB'), b.convert('RGB'))
                check_diff(diff, args.ring3, name, head == 0)


def check_diff(diff, output, name, primary):
    if primary:
        for box in CLOCKS:
            diff.paste((0, 0, 0), box)
    if diff.getbbox():
        diff.save(output / f'{name}-diff.png')
        raise AssertionError(f'{name}: mismatched RGB at {diff.getbbox()}')
    print(f'{name}: exact RGB outside the documented clock fields')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subcommands = parser.add_subparsers(dest='command', required=True)
    record = subcommands.add_parser('capture')
    record.add_argument('presenter', choices=('legacy', 'ring3', 'native'))
    record.add_argument('image', type=Path)
    record.add_argument('output', type=Path)
    record.add_argument('--shell', action='store_true', help='capture Start Home and search on both heads')
    record.add_argument('--left', action='store_true', help='put the 2x monitor to the left of the 1x primary')
    check = subcommands.add_parser('compare')
    check.add_argument('legacy', type=Path)
    check.add_argument('ring3', type=Path)
    check.add_argument('--shell', action='store_true', help='also compare the two Start scenes')
    args = parser.parse_args()
    if args.command == 'capture':
        capture(args)
    else:
        compare(args)


if __name__ == '__main__':
    main()
