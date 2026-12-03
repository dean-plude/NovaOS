#!/usr/bin/env python3
"""Build and optionally replay synchronous Win32 hide and minimize."""

import argparse
from pathlib import Path
import re
import subprocess


VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
MODE = '[GDI] 1920x1080 device, scale 1x -> 1920x1080 logical'
COMPOSED = re.compile(r'nova-wm: composed (\d+) Win32 windows, (?:full|partial), scene \d+')
VISIBILITY = re.compile(r'\[WM VISIBILITY\] (peer applied|native fallback) transaction (\d+) window (\d+) action (\d+)')
GUEST = r'C:\Tests\wmvisibility64.exe'


def build_fixture(output):
    output.mkdir(parents=True, exist_ok=True)
    source = Path(__file__).with_name('fixtures') / 'wm-visibility-client.c'
    binary = output / 'wmvisibility64.exe'
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(binary), '-luser32', '-lgdi32'], check=True)
    return binary


def verify_phase(text, phase, action):
    label = f'WM visibility fixture {phase}'
    begin = text.find(f'{label} begin')
    returned = text.find(f'{label} returned', max(begin, 0))
    verified = text.find(f'{label} verified', max(returned, 0))
    if not 0 <= begin < returned < verified:
        raise AssertionError(f'{phase}: incomplete visibility observations\n{text[-2500:]}')
    events = list(VISIBILITY.finditer(text, begin, verified))
    if action is None:
        if events:
            raise AssertionError(f'{phase}: SetWindowPos entered the explicit visibility lane\n{text[begin:verified]}')
        return None
    if (len(events) != 1 or events[0][1] != 'peer applied' or int(events[0][4]) != action or
            events[0].end() >= returned):
        raise AssertionError(f'{phase}: expected the peer transition before the public return\n{text[begin:verified]}')
    return int(events[0][2]), int(events[0][3])


def replay(image, output, binary):
    from wm_scene import Nova, RTC, active_claim, serial_text, wait_serial

    output.mkdir(parents=True, exist_ok=True)
    nova = Nova(str(image), work=str(output), puts=[(str(binary), GUEST)], vga=VGA,
                extra_args=RTC, boot_timeout=360)

    def wait_windows(start, count):
        def ready(text):
            claim = active_claim(serial_text(output))
            return claim is not None and any(int(event[1]) == count for event in COMPOSED.finditer(text))
        wait_serial(output, start, f'Ring 3 did not present {count} Win32 windows', ready, 60)

    def wait_marker(label, start, event):
        tail = wait_serial(output, start, f'{label} did not finish',
                           lambda text: f'{label} {event}' in text or f'{label} failed' in text or
                           f'{label} rejected' in text, 30)
        if f'{label} {event}' not in tail:
            raise AssertionError(tail)
        return tail

    try:
        if MODE not in serial_text(output):
            raise AssertionError(f'guest did not select {MODE}')
        log, ok = nova.run(f'start {GUEST}', 35)
        if not ok:
            raise AssertionError(log)
        mark = len(serial_text(output))
        nova.qmp.key('alt', 'f4')
        nova.move_to(0, 0)
        wait_serial(output, mark, 'fixture did not establish its first active window',
                    lambda text: 'WM visibility fixture initial ready' in text, 60)
        wait_windows(mark, 2)

        transactions = []
        for phase, key, action in (('hide', 'f6', 1), ('minimize', 'f8', 2), ('setpos', 'f11', None)):
            if transactions:
                mark = len(serial_text(output))
                nova.qmp.key('f7')
                wait_marker('WM visibility fixture restore', mark, 'verified')
                wait_windows(mark, 2)

            mark = len(serial_text(output))
            nova.qmp.key(key, hold=300)
            label = f'WM visibility fixture {phase}'
            result = verify_phase(wait_marker(label, mark, 'verified'), phase, action)
            if result:
                transactions.append(result)
            wait_windows(mark, 1)
            mark = len(serial_text(output))
            nova.qmp.key('f9')
            wait_marker(label, mark, 'keyboard verified')
            detail = f'peer token {result[0]} committed before ShowWindow returned' if result else 'native visibility flags'
            print(f'{phase}: {detail}; live flags and successor key routing verified', flush=True)

        if len(transactions) != 2 or transactions[0][0] >= transactions[1][0] or transactions[0][1] != transactions[1][1]:
            raise AssertionError('hide and minimize did not use distinct ordered tokens for the same window')
    finally:
        nova.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    build = commands.add_parser('build', help='compile the x64 fixture only')
    build.add_argument('output', type=Path)
    run = commands.add_parser('replay', help='run on an integrated visibility-authority image')
    run.add_argument('image', type=Path)
    run.add_argument('output', type=Path)
    run.add_argument('--binary', type=Path, help='previously built fixture')
    args = parser.parse_args()
    output = args.output.resolve()
    if args.command == 'build':
        print(build_fixture(output))
        return
    if not args.image.is_file():
        parser.error(f'image does not exist: {args.image}')
    binary = args.binary.resolve() if args.binary else build_fixture(output)
    if not binary.is_file():
        parser.error(f'fixture does not exist: {binary}')
    replay(args.image.resolve(), output, binary)


if __name__ == '__main__':
    main()
