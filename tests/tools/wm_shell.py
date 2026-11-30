#!/usr/bin/env python3
"""Replay Start Home or Alt+Tab and compare the displayed pixels.

Run capture on the baseline image and on a NOVA_WM_SCENE_TEST image using
the same NovaOS QEMU profile. Use --ring3 on the latter to require the
compositor's acknowledgement before comparing the resulting directories.
"""

import argparse
from pathlib import Path
import re
import time

from PIL import Image

from wm_scene import Nova, build_fixture, diff_rgb, serial_text, wait_serial

VGA = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
RTC = ('-rtc', 'base=2026-11-30T10:00:00,clock=vm')
PHASES = {'start-home': ('home', 'hover', 'activated'), 'switcher': ('switcher', 'selected')}


def start_home(nova, output, ring3):
    nova.qmp.key('alt', 'f4')
    nova.move_to(0, 0)
    time.sleep(.6)
    mark = len(serial_text(output))
    nova.qmp.key('meta_l')
    if ring3:
        wait_serial(output, mark, 'Start Home paint ACK missing',
                    re.compile(r'nova-wm: painted Start Home in Ring 3, scene \d+').search, 60)
    time.sleep(1.2)
    nova.shot(str(output / 'home.png'))

    nova.move_to(875, 515)
    time.sleep(.65)
    nova.shot(str(output / 'hover.png'))
    mark = len(serial_text(output))
    nova.click(875, 515)
    nova.move_to(0, 0)
    if ring3:
        wait_serial(output, mark, 'pinned Notepad tile did not activate',
                    re.compile(r'painted Notepad in Ring 3, 1 windows, 0 viewport bytes').search, 60)
    time.sleep(1.4)
    nova.shot(str(output / 'activated.png'))

    frames = [Image.open(output / f'{name}.png').convert('RGB') for name in PHASES['start-home']]
    assert all(frame.size == (1920, 1080) for frame in frames)
    assert all(diff_rgb(a, b, 1).getbbox() for a, b in zip(frames, frames[1:]))
    print('PASS Start Home, pin hover and Notepad activation')


def switcher(nova, output, ring3):
    def visible(name, point, rgb):
        path = output / f'{name}.png'
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            nova.shot(str(path))
            with Image.open(path) as raw:
                frame = raw.convert('RGB')
            if frame.size == (1920, 1080) and frame.getpixel(point) == rgb:
                return
            time.sleep(.3)
        raise AssertionError(f'{name}: expected {rgb} at {point}')

    def event(key, down):
        return {'type': 'key', 'data': {'key': {'type': 'qcode', 'data': key}, 'down': down}}

    log, ok = nova.run(r'start C:\Tests\wmscene64.exe pair', 35)
    assert ok, log
    nova.qmp.key('alt', 'f4')
    nova.move_to(0, 0)
    wait_serial(output, 0, 'both fixtures did not paint',
                lambda text: 'fixture front painted' in text and 'fixture back painted' in text, 60)
    visible('initial', (460, 325), (235, 200, 60))

    mark = len(serial_text(output))
    reply = nova.qmp.cmd('input-send-event', events=[event('alt', True), event('tab', True), event('tab', False)])
    assert 'return' in reply, reply
    if ring3:
        wait_serial(output, mark, 'Alt+Tab paint ACK missing',
                    re.compile(r'nova-wm: painted Alt\+Tab in Ring 3, scene \d+').search, 60)
    visible('switcher', (1050, 432), (96, 184, 248))
    reply = nova.qmp.cmd('input-send-event', events=[event('alt', False)])
    assert 'return' in reply, reply
    visible('selected', (460, 325), (25, 100, 195))
    print('PASS Alt+Tab highlighted a card and activated the back client')


def compare(scene, baseline, candidate):
    for phase in PHASES[scene]:
        name = f'{phase}.png'
        with Image.open(baseline / name) as a, Image.open(candidate / name) as b:
            diff = diff_rgb(a.convert('RGB'), b.convert('RGB'), 1)
        if diff.getbbox():
            diff.save(candidate / f'{phase}-diff.png')
            raise AssertionError(f'{name}: RGB differs at {diff.getbbox()}')
        print(f'PASS {name}: exact RGB outside clock fields')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest='action', required=True)
    capture = modes.add_parser('capture')
    capture.add_argument('scene', choices=PHASES)
    capture.add_argument('image', type=Path)
    capture.add_argument('output', type=Path)
    capture.add_argument('--ring3', action='store_true')
    check = modes.add_parser('compare')
    check.add_argument('scene', choices=PHASES)
    check.add_argument('baseline', type=Path)
    check.add_argument('candidate', type=Path)
    args = parser.parse_args()
    if args.action == 'compare':
        compare(args.scene, args.baseline, args.candidate)
        return

    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    puts = build_fixture(output) if args.scene == 'switcher' else []
    nova = Nova(str(args.image.resolve()), work=str(output), puts=puts, vga=VGA, extra_args=RTC, boot_timeout=360)
    try:
        run = start_home if args.scene == 'start-home' else switcher
        run(nova, output, args.ring3)
    finally:
        nova.close()


if __name__ == '__main__':
    main()
