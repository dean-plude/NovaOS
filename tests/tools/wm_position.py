#!/usr/bin/env python3
"""Build and optionally replay the synchronous Win32 SetWindowPos fixture."""

import argparse
from pathlib import Path
import re
import subprocess


VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
MODE = '[GDI] 1920x1080 device, scale 1x -> 1920x1080 logical'
COMPOSED = re.compile(r'nova-wm: composed 1 Win32 windows, (?:full|partial), scene \d+')
POSITION = re.compile(r'\[WM POSITION\] (peer applied|native fallback) transaction (\d+) window (\d+)')
TOOLCHAIN = {32: 'i686', 64: 'x86_64'}


def build_fixture(output, bits):
    output.mkdir(parents=True, exist_ok=True)
    source = Path(__file__).with_name('fixtures') / 'wm-position-client.c'
    binary = output / f'wmposition{bits}.exe'
    subprocess.run([f'{TOOLCHAIN[bits]}-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(binary), '-luser32', '-lgdi32'], check=True)
    return binary


def verify_phase(text, phase, expect_peer):
    label = f'WM position fixture {phase}'
    begin = text.find(f'{label} begin')
    returned = text.find(f'{label} returned', max(begin, 0))
    verified = text.find(f'{label} verified', max(returned, 0))
    if not 0 <= begin < returned < verified:
        raise AssertionError(f'{phase}: incomplete placement observations\n{text[-2500:]}')
    events = list(POSITION.finditer(text, begin, verified))
    if expect_peer:
        if len(events) != 1 or events[0][1] != 'peer applied' or events[0].end() >= returned:
            raise AssertionError(f'{phase}: peer apply did not precede the public return\n{text[begin:verified]}')
        return int(events[0][2])
    if events:
        raise AssertionError(f'{phase}: hidden window entered the peer placement lane\n{text[begin:verified]}')
    return None


def replay(image, output, binary, bits):
    from wm_scene import Nova, RTC, active_claim, serial_text, wait_serial

    output.mkdir(parents=True, exist_ok=True)
    guest = rf'C:\Tests\wmposition{bits}.exe'
    nova = Nova(str(image), work=str(output), puts=[(str(binary), guest)], vga=VGA,
                extra_args=RTC, boot_timeout=360)
    try:
        if MODE not in serial_text(output):
            raise AssertionError(f'guest did not select {MODE}')
        log, ok = nova.run(f'start {guest}', 35)
        if not ok:
            raise AssertionError(log)
        mark = len(serial_text(output))
        nova.qmp.key('alt', 'f4')
        nova.move_to(0, 0)
        wait_serial(output, mark, 'fixture did not observe its initial window',
                    lambda text: 'WM position fixture initial ready' in text, 60)

        def ready(text):
            claim = active_claim(text)
            return claim is not None and COMPOSED.search(text, claim.end()) is not None

        wait_serial(output, 0, 'Ring 3 did not present the single Win32 window', ready, 60)

        for phase, key, peer in (('visible', 'f6', True), ('hidden', 'f7', False)):
            mark = len(serial_text(output))
            # The next input record fences pending geometry. Hold the key
            # beyond the placement deadline so release cannot do that first.
            nova.qmp.key(key, hold=300)
            label = f'WM position fixture {phase}'
            tail = wait_serial(output, mark, f'{phase} SetWindowPos did not verify',
                               lambda text: any(f'{label} {event}' in text
                                                for event in ('verified', 'failed', 'wrong geometry')), 30)
            token = verify_phase(tail, phase, peer)
            if token:
                print(f'{phase}: peer transaction {token} committed before SetWindowPos returned', flush=True)
            else:
                print(f'{phase}: immediate native fallback', flush=True)
            print('  public Win32 and live desktop outer/client coordinates matched', flush=True)
    finally:
        nova.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    build = commands.add_parser('build', help='compile the fixture only')
    build.add_argument('output', type=Path)
    run = commands.add_parser('replay', help='run on an integrated position-authority image')
    run.add_argument('image', type=Path)
    run.add_argument('output', type=Path)
    run.add_argument('--binary', type=Path, help='previously built fixture')
    for command in (build, run):
        command.add_argument('--bits', type=int, choices=TOOLCHAIN, default=64,
                             help='Win32 client architecture (default: 64)')
    args = parser.parse_args()
    output = args.output.resolve()
    if args.command == 'build':
        print(build_fixture(output, args.bits))
        return
    if not args.image.is_file():
        parser.error(f'image does not exist: {args.image}')
    binary = args.binary.resolve() if args.binary else build_fixture(output, args.bits)
    if not binary.is_file():
        parser.error(f'fixture does not exist: {binary}')
    replay(args.image.resolve(), output, binary, args.bits)


if __name__ == '__main__':
    main()
