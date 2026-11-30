#!/usr/bin/env python3
"""Build and replay Win32 modal targeting from a disabled frame."""

import argparse
from pathlib import Path
import re
import subprocess


VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
MODE = '[GDI] 1920x1080 device, scale 1x -> 1920x1080 logical'
COMPOSED = re.compile(r'nova-wm: composed 4 Win32 windows, (?:full|partial), scene \d+')
MODAL = re.compile(r'\[WM MODAL\] (peer applied|native fallback) transaction (\d+) source (\d+) target (\d+)')
FAILED = re.compile(r'WM modal fixture \w+ failed')
GUEST = r'C:\Tests\wmmodal64.exe'
ROOT_POINT = (350, 395)


def build_fixture(output):
    output.mkdir(parents=True, exist_ok=True)
    source = Path(__file__).with_name('fixtures') / 'wm-modal-client.c'
    binary = output / 'wmmodal64.exe'
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(binary), '-luser32', '-lgdi32'], check=True)
    return binary


def verify_phase(text, phase, target):
    label = f'WM modal fixture {phase}'
    activation = f'{label} activated {target}'
    keyboard = f'{label} keyboard verified'
    if text.count(activation) != 1 or text.count(keyboard) != 1 or text.index(activation) >= text.index(keyboard):
        raise AssertionError(f'{phase}: expected one activation before the target received its key\n{text}')
    events = list(MODAL.finditer(text))
    if phase == 'native':
        if events:
            raise AssertionError(f'right press entered the delegated modal lane\n{text}')
        return None
    if len(events) != 1 or events[0][1] != 'peer applied' or events[0].end() >= text.index(activation):
        raise AssertionError(f'expected one peer decision before the upper target activated\n{text}')
    token, source, selected = (int(events[0][index]) for index in (2, 3, 4))
    if not (token and source and selected and source != selected):
        raise AssertionError(f'invalid peer commit\n{text}')
    return token


def replay(image, output, binary):
    from wm_scene import Nova, RTC, active_claim, serial_text, wait_serial

    output.mkdir(parents=True, exist_ok=True)
    nova = Nova(str(image), work=str(output), puts=[(str(binary), GUEST)],
                vga=VGA, extra_args=RTC, boot_timeout=360)

    def wait_marker(start, marker):
        tail = wait_serial(output, start, f'{marker} was not observed',
                           lambda text: marker in text or FAILED.search(text), 30)
        if marker not in tail or FAILED.search(tail):
            raise AssertionError(tail)

    try:
        if MODE not in serial_text(output):
            raise AssertionError(f'guest did not select {MODE}')
        log, ok = nova.run(f'start {GUEST}', 35)
        if not ok:
            raise AssertionError(log)
        mark = len(serial_text(output))
        nova.qmp.key('alt', 'f4')
        nova.move_to(0, 0)
        wait_marker(mark, 'WM modal fixture peer armed')

        def ready(text):
            claim = active_claim(text)
            return claim is not None and COMPOSED.search(text, claim.end()) is not None

        wait_serial(output, 0, 'Ring 3 did not present the four Win32 windows', ready, 60)

        nova.move_to(*ROOT_POINT)
        mark = len(serial_text(output))
        nova.hmp('mouse_button 1')
        try:
            # Keep the button held until the peer has decided. The release
            # record would otherwise fence the pending press.
            wait_serial(output, mark, 'the disabled-frame press did not reach the peer',
                        MODAL.search, 20)
            wait_marker(mark, 'WM modal fixture peer activated upper')
        finally:
            nova.hmp('mouse_button 0')
        nova.qmp.key('f9')
        wait_marker(mark, 'WM modal fixture peer keyboard verified')
        token = verify_phase(serial_text(output)[mark:], 'peer', 'upper')
        print(f'left press: peer token {token} activated the upper owned window, which received the key', flush=True)

        mark = len(serial_text(output))
        nova.qmp.key('f7')
        wait_marker(mark, 'WM modal fixture native armed')
        nova.move_to(*ROOT_POINT)
        mark = len(serial_text(output))
        nova.hmp('mouse_button 2')
        try:
            wait_marker(mark, 'WM modal fixture native activated lower')
            # Release over empty desktop so right-up cannot raise the root's
            # owned target a second time through the legacy branch.
            nova.move_to(36, 820)
        finally:
            nova.hmp('mouse_button 0')
        nova.qmp.key('f9')
        wait_marker(mark, 'WM modal fixture native keyboard verified')
        verify_phase(serial_text(output)[mark:], 'native', 'lower')
        print('right press: native routing selected the reordered lower owned window, which received the key', flush=True)
    finally:
        nova.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    build = commands.add_parser('build', help='compile the x64 fixture only')
    build.add_argument('output', type=Path)
    run = commands.add_parser('replay', help='replay on an integrated modal-authority image')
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
