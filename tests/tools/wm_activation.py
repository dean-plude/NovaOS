#!/usr/bin/env python3
"""Build and optionally replay synchronous Win32 foreground activation."""

import argparse
from pathlib import Path
import re
import subprocess


VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
MODE = '[GDI] 1920x1080 device, scale 1x -> 1920x1080 logical'
COMPOSED = re.compile(r'nova-wm: composed 2 Win32 windows, (?:full|partial), scene \d+')
ACTIVATION = re.compile(r'\[WM ACTIVATION\] (peer applied|native fallback) transaction (\d+) window (\d+)(?: raises (\d+))?')
GUEST = r'C:\Tests\wmactivation64.exe'


def build_fixture(output):
    output.mkdir(parents=True, exist_ok=True)
    source = Path(__file__).with_name('fixtures') / 'wm-activation-client.c'
    binary = output / 'wmactivation64.exe'
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(binary), '-luser32', '-lgdi32'], check=True)
    return binary


def verify_phase(text, phase, expect_peer):
    label = f'WM activation fixture {phase}'
    begin = text.find(f'{label} begin')
    returned = text.find(f'{label} returned', max(begin, 0))
    verified = text.find(f'{label} verified', max(returned, 0))
    if not 0 <= begin < returned < verified:
        raise AssertionError(f'{phase}: incomplete active-window evidence\n{text[-2500:]}')
    events = list(ACTIVATION.finditer(text, begin, verified))
    if expect_peer:
        if (len(events) != 1 or events[0][1] != 'peer applied' or events[0][4] != '1' or
                events[0].end() >= returned):
            raise AssertionError(f'{phase}: expected one peer raise before the public return\n{text[begin:verified]}')
        return int(events[0][2])
    if events:
        raise AssertionError(f'{phase}: capture-gated operation entered peer activation\n{text[begin:verified]}')
    return None


def replay(image, output, binary):
    from wm_scene import Nova, RTC, active_claim, serial_text, wait_serial

    output.mkdir(parents=True, exist_ok=True)
    nova = Nova(str(image), work=str(output), puts=[(str(binary), GUEST)],
                vga=VGA, extra_args=RTC, boot_timeout=360)
    try:
        if MODE not in serial_text(output):
            raise AssertionError(f'guest did not select {MODE}')
        log, ok = nova.run(f'start {GUEST}', 35)
        if not ok:
            raise AssertionError(log)
        mark = len(serial_text(output))
        nova.qmp.key('alt', 'f4')
        nova.move_to(0, 0)
        wait_serial(output, mark, 'the Win32 fixture did not establish its initial binding',
                    lambda text: 'WM activation fixture initial ready' in text, 60)

        def ready(text):
            claim = active_claim(text)
            return claim is not None and COMPOSED.search(text, claim.end()) is not None

        wait_serial(output, 0, 'Ring 3 did not present the two Win32 windows', ready, 60)

        for phase, key, peer in (('visible', 'f6', True), ('native', 'f7', False)):
            mark = len(serial_text(output))
            # Let the offer resolve before the key-release record fences it.
            nova.qmp.key(key, hold=300)
            label = f'WM activation fixture {phase}'
            tail = wait_serial(output, mark, f'{phase} foreground call did not verify',
                               lambda text: any(f'{label} {event}' in text
                                                for event in ('verified', 'failed', 'rejected')), 30)
            token = verify_phase(tail, phase, peer)
            mark = len(serial_text(output))
            nova.qmp.key('f9')
            tail = wait_serial(output, mark, f'{phase} keyboard input did not reach the target',
                               lambda text: f'{label} keyboard verified' in text or f'{label} failed' in text, 30)
            if f'{label} keyboard verified' not in tail:
                raise AssertionError(tail)
            if token:
                print(f'{phase}: peer transaction {token} committed before SetForegroundWindow returned', flush=True)
            else:
                print(f'{phase}: BringWindowToTop used the synchronous capture path', flush=True)
            print('  public focus, live active flags, overlap order, and keyboard target matched', flush=True)
    finally:
        nova.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    build = commands.add_parser('build', help='compile the x64 fixture only')
    build.add_argument('output', type=Path)
    run = commands.add_parser('replay', help='run on an integrated activation-authority image')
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
