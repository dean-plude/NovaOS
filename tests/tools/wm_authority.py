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


def capture(nova, output, phase, samples, expected=None):
    deadline = time.monotonic() + 15
    path = output / f'{phase}.png'
    while time.monotonic() < deadline:
        nova.shot(str(path))
        image = open_frame(path, 1)
        if all(image.getpixel(point) == rgb for point, rgb in samples) and (
                expected is None or diff_rgb(expected, image, 1).getbbox() is None):
            return image
        time.sleep(0.3)
    if expected is not None:
        diff_rgb(expected, image, 1).save(output / f'{phase}-diff.png')
    raise AssertionError(f'{phase}: displayed pixels did not reach the expected frame')


def decision(output, start, pattern, match):
    def wanted(text):
        return next((event for event in pattern.finditer(text) if match(event)), None)
    log = wait_serial(output, start, 'peer decision missing', wanted)
    return wanted(log)


def verify_capture(nova, out):
    capture_event = re.compile(r'\[WM CAPTURE\] peer applied transaction (\d+) source (\d+) target (\d+)')

    def shortcut(key, acquired):
        mark = len(serial_text(out))
        nova.qmp.key(key)
        action = 'acquired' if acquired else 'released'
        wait_serial(out, mark, f'client did not report capture {action}',
                    lambda text: f'WM scene fixture capture {action}' in text)
        return decision(out, mark, capture_event,
                        lambda event: event[2] == event[3] if acquired else event[3] == '0')

    def mouse(point, expected):
        mark = len(serial_text(out))
        nova.click(*point)
        wait_serial(out, mark, f'{expected} did not receive the mouse button',
                    lambda text: f'WM scene fixture {expected} received left down' in text)

    acquire_front = shortcut('f4', True)
    mouse((285, 250), 'front')
    release_front = shortcut('f5', False)
    mouse((285, 250), 'back')
    acquire_back = shortcut('f4', True)
    mouse((850, 420), 'back')
    release_back = shortcut('f5', False)
    mouse((850, 420), 'front')
    assert acquire_front[2] == release_front[2] and acquire_back[2] == release_back[2]
    assert acquire_front[2] != acquire_back[2]
    tokens = [int(event[1]) for event in (acquire_front, release_front, acquire_back, release_back)]
    assert tokens == sorted(set(tokens))
    nova.move_to(0, 0)
    print('SetCapture and ReleaseCapture: ordered Win32 x86/x64 decisions and out-of-client mouse routing', flush=True)


def verify_client_hit(nova, out):
    hit = re.compile(r'\[WM CLICK\] peer applied transaction (\d+) target (\d+)')

    def press(x, y, expected):
        nova.move_to(x, y)
        time.sleep(0.4)
        mark = len(serial_text(out))
        nova.hmp('mouse_button 1')
        try:
            event = decision(out, mark, hit, lambda record: int(record[2]) > 0)
            wait_serial(out, mark, f'{expected} did not receive the mouse button',
                        lambda text: f'WM scene fixture {expected} received left down' in text)
        finally:
            nova.hmp('mouse_button 0')
        return event

    back = press(285, 250, 'back')
    front = press(850, 420, 'front')
    assert int(front[1]) > int(back[1]) and front[2] != back[2]
    nova.move_to(0, 0)
    print('Ordinary hit test: ordered peer decisions and mouse delivery to both client ABIs', flush=True)


def verify_right_hit(nova, out):
    hit = re.compile(r'\[WM RIGHT CLICK\] peer applied transaction (\d+) target (\d+)')
    x64 = (285, 250)
    wow64 = (850, 420)

    def verify_press(start, end, receiver, peer):
        nova.move_to(*start)
        mark = len(serial_text(out))

        def notified(event):
            marker = f'WM scene fixture {receiver} received {event}'
            return wait_serial(out, mark, f'{receiver} did not receive {event}', lambda text: marker in text)

        nova.hmp('mouse_button 2')
        try:
            event = decision(out, mark, hit, lambda record: int(record[2]) > 0) if peer else None
            notified('right down')
            nova.move_to(*end)
        finally:
            nova.hmp('mouse_button 0')
        notified('right up')
        nova.qmp.key('f11')
        completed = notified('F11')
        messages = re.findall(r'WM scene fixture (front|back) received (right down|right up|F11)', completed)
        assert messages == [(receiver, 'right down'), (receiver, 'right up'), (receiver, 'F11')]
        assert 'invalid right button mask' not in completed
        assert len(hit.findall(completed)) == int(peer)
        return event

    back = verify_press(x64, wow64, 'back', True)
    front = verify_press(wow64, x64, 'front', True)
    assert int(front[1]) > int(back[1]) and front[2] != back[2]

    mark = len(serial_text(out))
    nova.qmp.key('f4')
    wait_serial(out, mark, 'front did not acquire explicit capture',
                lambda text: 'WM scene fixture capture acquired' in text)
    try:
        verify_press(x64, wow64, 'front', False)
    finally:
        mark = len(serial_text(out))
        nova.qmp.key('f5')
        wait_serial(out, mark, 'front did not release explicit capture',
                    lambda text: 'WM scene fixture capture released' in text)
    nova.move_to(0, 0)
    print('Right press: ordered x64/WoW64 peer decisions, captured release, keyboard focus and native explicit capture',
          flush=True)


def verify_close_release(nova, out):
    close = re.compile(r'\[WM CLOSE\] peer applied transaction (\d+) armed (\d+) target (\d+)')

    def request(button, release, accepted):
        nova.move_to(*button)
        time.sleep(0.6)
        mark = len(serial_text(out))
        nova.hmp('mouse_button 1')
        try:
            time.sleep(0.2)
            if release != button:
                nova.move_to(*release)
        finally:
            nova.hmp('mouse_button 0')
        event = decision(out, mark, close,
                         lambda item: item[3] == (item[2] if accepted else '0'))
        return mark, event

    def app(mark, phrase):
        return wait_serial(out, mark, phrase, lambda text: f'WM scene fixture {phrase}' in text)

    previous_token = 0
    targets = set()
    for receiver, client, button in (
        ('back', (285, 250), (727, 170)),
        ('front', (850, 420), (890, 270)),
    ):
        nova.click(*client)
        mark = len(serial_text(out))
        nova.qmp.key('f12')
        app(mark, f'{receiver} close armed')

        mark, cancelled = request(button, client, False)
        nova.qmp.key('f11')
        log = app(mark, f'{receiver} received F11')
        assert 'SC_CLOSE' not in log and 'WM_CLOSE' not in log

        mark, vetoed = request(button, button, True)
        log = app(mark, 'vetoed SC_CLOSE')
        assert log.count('received exact SC_CLOSE') == 1 and 'received WM_CLOSE' not in log

        mark, closed = request(button, button, True)
        log = app(mark, 'destroyed after close')
        messages = re.findall(r'WM scene fixture (received exact SC_CLOSE|received WM_CLOSE|destroyed after close)', log)
        assert messages == ['received exact SC_CLOSE', 'received WM_CLOSE', 'destroyed after close']
        assert len({cancelled[2], vetoed[2], closed[2]}) == 1
        assert previous_token < int(cancelled[1]) < int(vetoed[1]) < int(closed[1])
        previous_token = int(closed[1])
        targets.add(closed[2])
    assert len(targets) == 2
    print('Caption Close: peer cancellation, application veto and stock close messages on x64 and WoW64',
          flush=True)


def replay(nova, out, keyboard_snap, pointer_capture, client_hit, right_hit, close_release):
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
    if pointer_capture:
        verify_capture(nova, out)
        capture(nova, out, 'after-pointer-capture', [((590, 410), FRONT)], initial)
    if client_hit:
        verify_client_hit(nova, out)
        capture(nova, out, 'after-client-hit', [((590, 410), FRONT)], initial)

    if right_hit:
        verify_right_hit(nova, out)
        capture(nova, out, 'after-right-hit', [((590, 410), FRONT)], initial)

    if close_release:
        verify_close_release(nova, out)
        return

    if keyboard_snap:
        def shortcut(key, action, phase, samples, restored=False):
            mark = len(serial_text(out))
            nova.qmp.key('meta_l', key, hold=550)
            event = decision(out, mark, GEOMETRY, lambda record: record[3] == str(action))
            frame = capture(nova, out, phase, samples, initial if restored else None)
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
    capture(nova, out, 'restored', [((590, 410), FRONT)], initial)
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
    parser.add_argument('--pointer-capture', action='store_true')
    parser.add_argument('--client-hit', action='store_true')
    parser.add_argument('--right-hit', action='store_true')
    parser.add_argument('--close-release', action='store_true')
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    nova = Nova(str(args.image.resolve()), work=str(out), puts=build_fixture(out), vga=VGA,
                extra_args=RTC, boot_timeout=360)
    try:
        replay(nova, out, args.keyboard_snap, args.pointer_capture, args.client_hit, args.right_hit, args.close_release)
    finally:
        nova.close()


if __name__ == '__main__':
    main()
