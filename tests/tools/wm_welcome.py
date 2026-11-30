#!/usr/bin/env python3
"""QMP parity for ordinary Welcome.

    python3 tests/tools/wm_welcome.py capture legacy LEGACY.img build/welcome-legacy
    python3 tests/tools/wm_welcome.py capture ring3 SCENE.img build/welcome-ring3
    python3 tests/tools/wm_welcome.py compare build/welcome-legacy build/welcome-ring3

Use matched normal-session images. The replay exits without finishing
the wizard, so it leaves the user name unchanged. With --all-pages it
accepts the current time zone to reach the remaining pages.
"""

import argparse
from pathlib import Path
import re
import time

from wm_scene import (
    CLAIM, RELEASE, RTC, VIEWPORTS, Nova, active_claim, diff_rgb, open_frame, serial_text, wait_serial,
)

VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
ACK = re.compile(r'nova-wm: painted Welcome (Intro|Name|Time zone|Keyboard|Display|Finish) in Ring 3, name bytes (\d+), '
                 r'next (enabled|disabled), scene (\d+)')
PANEL = (32, 32, 32)
ACCENT = (76, 194, 255)
CARD = (47, 47, 47)
PHASES = {
    'intro': (0, True),
    'name-initial': (1, None),
    'name-empty': (1, False),
    'name-dot': (1, False),
    'name-valid': (1, True),
    'time-zone-native': (2, True),
    'keyboard': (3, True),
    'keyboard-typed': (3, True),
    'display': (4, True),
    'finish': (5, True),
    'time-zone-returned': (2, True),
    'name-returned': (1, True),
    'intro-returned': (0, True),
}


LATER_PHASES = {'keyboard', 'keyboard-typed', 'display', 'finish', 'time-zone-returned'}


def welcome_panel(image):
    """Locate the stock 200 by 480 panel by its uninterrupted left margin."""
    pixels = image.load()
    for y in range(280, 685, 17):
        x = 300
        while x < 1100:
            if pixels[x, y] != PANEL:
                x += 1
                continue
            end = x + 1
            while end < image.width and pixels[end, y] == PANEL:
                end += 1
            if end - x == 200:
                top, bottom = y, y
                while top and pixels[x + 2, top - 1] == PANEL:
                    top -= 1
                while bottom + 1 < image.height and pixels[x + 2, bottom + 1] == PANEL:
                    bottom += 1
                if bottom - top + 1 == 480:
                    return x, top
            x = end
    return None


def phase_matches(image, phase):
    origin = welcome_panel(image)
    if origin is None:
        return False
    x, y = origin
    step, enabled = PHASES[phase]
    if image.getpixel((x + 30, y + 148 + 30 * step)) != ACCENT:
        return False
    if enabled is not None:
        return image.getpixel((x + 720 - 28 - 132 + 12, y + 480 - 28 - 16)) == (ACCENT if enabled else CARD)
    return True


def committed(log, since, page, name_bytes, enabled):
    claim = active_claim(log)
    if claim is None or tuple(map(int, claim.groups())) != (*VIEWPORTS[1], 1):
        return False
    hits = list(ACK.finditer(log, max(since, claim.end())))
    if not hits:
        return False
    latest = hits[-1]
    return (latest[1] == page and (name_bytes is None or int(latest[2]) == name_bytes) and
            (enabled is None or (latest[3] == 'enabled') == enabled))


def frame(nova, output, presenter, phase, since, name_bytes=None, *, timezone_ring3=False):
    page_index, enabled = PHASES[phase]
    page = ('Intro', 'Name', 'Time zone' if timezone_ring3 else None, 'Keyboard', 'Display', 'Finish')[page_index]
    if presenter == 'ring3':
        if page:
            wait_serial(output, 0, f'{phase}: no current Welcome paint ACK',
                        lambda text: committed(text, since, page, name_bytes, enabled), timeout=60)
        else:
            wait_serial(output, since, 'Time zone did not release the scene lease', RELEASE.search, timeout=60)

    path = output / f'{phase}.png'
    deadline = time.monotonic() + 30
    previous = None
    while time.monotonic() < deadline:
        nova.shot(str(path))
        image = open_frame(path, 1)
        if phase_matches(image, phase):
            if previous is not None and diff_rgb(previous, image, 1).getbbox() is None:
                log = serial_text(output)
                if presenter == 'ring3':
                    if page and not committed(log, since, page, name_bytes, enabled):
                        raise AssertionError(f'{phase} lost its current Welcome acknowledgement')
                    if page is None and active_claim(log) is not None:
                        raise AssertionError('unsupported Time zone page retained a Ring 3 scene')
                elif CLAIM.search(log):
                    raise AssertionError('legacy image unexpectedly claimed a Ring 3 scene')
                print(f'{phase}: stable stock page pixels', flush=True)
                return
            previous = image
        else:
            previous = None
        time.sleep(0.35)
    raise AssertionError(f'{phase}: expected sidebar and Next pixels did not settle')


def capture(args):
    if not args.image.is_file():
        raise FileNotFoundError(args.image)
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    nova = Nova(str(args.image.resolve()), work=str(output), vga=VGA, extra_args=RTC, boot_timeout=360)
    try:
        nova.qmp.key('alt', 'f4')
        time.sleep(0.6)
        nova.qmp.key('meta_l')
        time.sleep(0.6)
        since = len(serial_text(output))
        nova.qmp.type('welcome\n')
        wait_serial(output, since, 'manual Welcome did not open',
                    lambda log: '[WELCOME] Open (started by hand)' in log)
        nova.move_to(0, 0)
        frame(nova, output, args.presenter, 'intro', since, 0)

        since = len(serial_text(output))
        nova.qmp.key('ret')
        wait_serial(output, since, 'Name page was not opened', lambda log: '[WELCOME] Page 2' in log)
        frame(nova, output, args.presenter, 'name-initial', since)

        since = len(serial_text(output))
        for _ in range(21):
            nova.qmp.key('backspace', hold=30)
            time.sleep(0.08)
        # A clean registry can already have an empty Name page.
        empty_mark = since if args.presenter == 'legacy' or not committed(
            serial_text(output), 0, 'Name', 0, False) else 0
        frame(nova, output, args.presenter, 'name-empty', empty_mark, 0)

        since = len(serial_text(output))
        nova.qmp.type('m4qa.')
        frame(nova, output, args.presenter, 'name-dot', since, 5)
        since = len(serial_text(output))
        nova.qmp.key('backspace')
        frame(nova, output, args.presenter, 'name-valid', since, 4)

        since = len(serial_text(output))
        nova.qmp.key('ret')
        wait_serial(output, since, 'Time zone page did not open', lambda log: '[WELCOME] Page 3' in log)
        timezone_ring3 = args.timezone_ring3 or args.all_pages
        frame(nova, output, args.presenter, 'time-zone-native', since, timezone_ring3=timezone_ring3)

        if args.all_pages:
            since = len(serial_text(output))
            nova.qmp.key('ret')
            wait_serial(output, since, 'Keyboard page did not open', lambda log: '[WELCOME] Page 4' in log)
            frame(nova, output, args.presenter, 'keyboard', since)
            typed = len(serial_text(output))
            nova.qmp.type('123')
            wait_serial(output, typed, 'Keyboard test characters were not delivered',
                        lambda log: '[WELCOME] Typed "123"' in log)
            frame(nova, output, args.presenter, 'keyboard-typed', since)
            before, after = (open_frame(output / f'{phase}.png', 1) for phase in ('keyboard', 'keyboard-typed'))
            x, y = welcome_panel(before)
            if diff_rgb(before, after, 1).crop((x, y, x + 720, y + 480)).getbbox() is None:
                raise AssertionError('Keyboard test characters did not change the client pixels')

            for phase, page in (('display', 5), ('finish', 6)):
                since = len(serial_text(output))
                nova.qmp.key('ret')
                wait_serial(output, since, f'{phase} page did not open',
                            lambda log: f'[WELCOME] Page {page}' in log)
                frame(nova, output, args.presenter, phase, since)

            for page in ('Display', 'Keyboard', 'Time zone'):
                since = len(serial_text(output))
                nova.qmp.key('esc')
                if args.presenter == 'ring3':
                    wait_serial(output, 0, f'{page} was not repainted after Back',
                                lambda log: committed(log, since, page, 0, True))
                else:
                    time.sleep(0.45)
            frame(nova, output, args.presenter, 'time-zone-returned', since, 0, timezone_ring3=True)
            if RELEASE.search(serial_text(output)[typed:]):
                raise AssertionError('later Welcome pages released the Ring 3 scene')

        since = len(serial_text(output))
        nova.qmp.key('esc')
        frame(nova, output, args.presenter, 'name-returned', since, 4)
        since = len(serial_text(output))
        nova.qmp.key('esc')
        frame(nova, output, args.presenter, 'intro-returned', since, 0)
        nova.qmp.key('esc')
        if '[WELCOME] Finished:' in serial_text(output):
            raise AssertionError('replay saved the wizard')
    finally:
        nova.close()


def compare(args):
    for phase in PHASES:
        if phase in LATER_PHASES and not args.all_pages:
            continue
        legacy, ring3 = (open_frame(directory / f'{phase}.png', 1) for directory in (args.legacy, args.ring3))
        if not phase_matches(legacy, phase) or not phase_matches(ring3, phase):
            raise AssertionError(f'{phase}: not the expected Welcome phase')
        origin = welcome_panel(legacy)
        if origin != welcome_panel(ring3):
            raise AssertionError(f'{phase}: Welcome client moved between images')
        diff = diff_rgb(legacy, ring3, 1)
        if phase in ('time-zone-native', 'time-zone-returned'):
            x, y = origin
            # Time zone's live local-time sentence can cross a minute while capturing.
            diff.paste((0, 0, 0), (x + 228, y + 68, x + 720, y + 85))
        if diff.getbbox():
            diff.save(args.ring3 / f'{phase}-diff.png')
            raise AssertionError(f'{phase}: RGB differs at {diff.getbbox()}')
        print(f'{phase}: exact RGB outside the clock fields')

    edited = open_frame(args.ring3 / 'name-valid.png', 1)
    returned = open_frame(args.ring3 / 'name-returned.png', 1)
    x, y = welcome_panel(edited)
    client = (x, y, x + 720, y + 480)
    if diff_rgb(edited, returned, 1).crop(client).getbbox():
        raise AssertionError('returning from the native page changed the edited Name client')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    record = commands.add_parser('capture')
    record.add_argument('presenter', choices=('legacy', 'ring3'))
    record.add_argument('image', type=Path)
    record.add_argument('output', type=Path)
    record.add_argument('--timezone-ring3', action='store_true')
    check = commands.add_parser('compare')
    check.add_argument('legacy', type=Path)
    check.add_argument('ring3', type=Path)
    for command in (record, check):
        command.add_argument('--all-pages', action='store_true')
    args = parser.parse_args()
    (capture if args.command == 'capture' else compare)(args)


if __name__ == '__main__':
    main()
