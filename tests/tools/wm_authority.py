#!/usr/bin/env python3
"""Optional NovaOS QEMU replay for Ring 3 caption, geometry and focus decisions."""

import argparse
from pathlib import Path
import re
import time

from wm_scene import Nova, RTC, BACK, FRONT, build_fixture, diff_rgb, open_frame, serial_text, wait_serial


VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
GEOMETRY = re.compile(r'\[WM GEOMETRY\] peer applied transaction (\d+) window (\d+) action (\d+)')
FOCUS = re.compile(r'\[WM FOCUS\] peer applied transaction (\d+) source (\d+) target (\d+)')


def capture(nova, output, phase, samples):
    deadline = time.monotonic() + 15
    path = output / f'{phase}.png'
    while time.monotonic() < deadline:
        nova.shot(str(path))
        image = open_frame(path, 1)
        if all(image.getpixel(point) == rgb for point, rgb in samples):
            return image
        time.sleep(0.3)
    raise AssertionError(f'{phase}: wrong client pixels')


def decision(output, start, pattern, match):
    def wanted(text):
        return next((event for event in pattern.finditer(text) if match(event)), None)
    log = wait_serial(output, start, 'peer decision missing', wanted)
    return wanted(log)


def replay(nova, out, keyboard_snap):
    log, ok = nova.run(r'C:\Windows\System32\nova-wm.exe', 35)
    if not ok or 'ordinary launch has no compositor role' not in log:
        raise AssertionError('ordinary caller did not receive the expected role denial')
    log, ok = nova.run(r'start C:\Tests\wmscene64.exe pair', 35)
    if not ok:
        raise AssertionError(log)
    nova.qmp.key('alt', 'f4')
    wait_serial(out, 0, 'Ring 3 did not compose both windows',
                re.compile(r'nova-wm: composed 2 Win32 windows, full').search, 60)
    nova.move_to(0, 0)
    initial = capture(nova, out, 'initial', [((590, 410), FRONT)])

    if keyboard_snap:
        def shortcut(key, action, phase, samples, restored=False):
            mark = len(serial_text(out))
            nova.qmp.key('meta_l', key, hold=550)
            event = decision(out, mark, GEOMETRY, lambda record: record[3] == str(action))
            frame = capture(nova, out, phase, samples)
            if restored and diff_rgb(initial, frame, 1).getbbox():
                raise AssertionError(f'{phase}: restore did not reproduce the original frame')
            if 'tile' in phase:
                opposite = (1300, 400) if key == 'left' else (400, 400)
                if frame.getpixel(opposite) == FRONT:
                    raise AssertionError(f'{phase}: tile extends to the opposite half')
            return event

        geometry = (
            shortcut('left', 5, 'key-tile-left', [((300, 410), FRONT)]),
            shortcut('right', 2, 'key-restored-left', [((590, 410), FRONT)], restored=True),
            shortcut('right', 5, 'key-tile-right', [((1300, 410), FRONT)]),
            shortcut('left', 2, 'key-restored-right', [((590, 410), FRONT)], restored=True),
            shortcut('up', 1, 'key-maximized', [((1300, 410), FRONT)]),
            shortcut('down', 2, 'key-restored-max', [((590, 410), FRONT)], restored=True),
        )
        tokens = [int(event[1]) for event in geometry]
        if len({event[2] for event in geometry}) != 1 or tokens != sorted(set(tokens)):
            raise AssertionError('snap decisions changed source or reused tokens')
        print('Win+arrows: six peer decisions, exact restored RGB frames and correct tile extents', flush=True)

    def caption(x, y, action):
        mark = len(serial_text(out))
        nova.click(x, y)
        return decision(out, mark, GEOMETRY, lambda event: event[3] == str(action))

    def motion(x, y, dx, dy, action):
        nova.move_to(x, y)
        nova.hmp('mouse_button 1')
        time.sleep(0.3)
        mark = len(serial_text(out))
        nova.hmp(f'mouse_move {dx} {dy}')
        event = decision(out, mark, GEOMETRY, lambda record: record[3] == str(action))
        nova.hmp('mouse_button 0')
        nova.move_to(0, 0)
        return event

    first = caption(846, 270, 1)
    nova.move_to(0, 0)
    capture(nova, out, 'maximized', [((1300, 400), FRONT)])
    restored = caption(1850, 15, 2)
    nova.move_to(0, 0)
    restored_frame = capture(nova, out, 'restored', [((590, 410), FRONT)])
    if diff_rgb(initial, restored_frame, 1).getbbox():
        raise AssertionError('restore did not reproduce the original frame')
    print('maximize and restore: peer ACKs and exact restored frame')

    moved = motion(532, 270, 80, 50, 3)
    capture(nova, out, 'dragged', [((435, 335), BACK), ((590, 445), FRONT)])
    sized = motion(992, 631, 90, 55, 4)
    capture(nova, out, 'resized', [((1040, 665), FRONT)])
    print('drag and resize: peer ACKs and expected client pixels')

    mark = len(serial_text(out))
    nova.qmp.key('f6')
    wait_serial(out, mark, 'fixture could not move back to known coordinates',
                lambda text: 'WM scene fixture moved' in text)
    nova.qmp.key('f7')
    wait_serial(out, mark, 'fixture could not resize to known coordinates',
                lambda text: 'WM scene fixture resized' in text)
    mark = len(serial_text(out))
    nova.click(1040, 355)
    focus = decision(out, mark, FOCUS, lambda event: event[3] not in ('0', event[2]))
    mark = len(serial_text(out))
    nova.qmp.key('f9')
    wait_serial(out, mark, 'input did not reach the new foreground window',
                lambda text: 'WM scene fixture back received F9' in text)
    nova.move_to(0, 0)
    capture(nova, out, 'minimized', [((590, 410), BACK)])

    records = (first, restored, moved, sized, focus)
    if len({record[2] for record in records}) != 1:
        raise AssertionError('the decisions referred to different source windows')
    tokens = [int(record[1]) for record in records]
    if tokens != sorted(set(tokens)):
        raise AssertionError('the broker reused an authority token')
    print('minimize: peer activated the successor and keyboard input reached it')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--keyboard-snap', action='store_true')
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    nova = Nova(str(args.image.resolve()), work=str(out), puts=build_fixture(out), vga=VGA,
                extra_args=RTC, boot_timeout=360)
    try:
        replay(nova, out, args.keyboard_snap)
    finally:
        nova.close()


if __name__ == '__main__':
    main()
