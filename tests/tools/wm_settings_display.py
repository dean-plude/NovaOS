#!/usr/bin/env python3
"""Compare System, Display and returned System on matched NovaOS images.

    python3 tests/tools/wm_settings_display.py legacy LEGACY.img build/settings-legacy
    python3 tests/tools/wm_settings_display.py ring3 RING3.img build/settings-ring3 --display-ring3
    python3 tests/tools/wm_settings_display.py compare build/settings-legacy build/settings-ring3

Capture uses macOS-native QEMU and a disposable NovaOS data disk. Omit
--display-ring3 to verify the earlier stage's native Display fallback.
Only the clocks and System's live memory/uptime readings may vary.
"""

import argparse
from pathlib import Path
import re
import time

from PIL import ImageChops

from wm_scene import CLAIM, CLOCKS, RELEASE, RTC, VIEWPORTS, Nova, open_frame, serial_text, wait_serial

PHASES = ('system', 'display', 'returned')
ACK = re.compile(r'nova-wm: painted Settings (System|Display) in Ring 3, scene (\d+)')
CLIENT_W, CLIENT_H = 860, 580
PANEL_W, NAV_TOP, ITEM_H = 200, 104, 36
DIVIDER, PANEL, ACCENT = (58, 58, 58), (32, 32, 32), (76, 194, 255)
PAGE_INDEX = {'System': 0, 'Display': 2}


def client_position(frame, page, scale):
    pixels = frame.load()
    width, height = frame.size
    sidebar_last = (PANEL_W - 1) * scale
    for y in range(0, height - CLIENT_H * scale + 1, scale):
        for divider_x in range(sidebar_last, width - (CLIENT_W - PANEL_W) * scale, scale):
            if pixels[divider_x, y] != DIVIDER:
                continue
            x = divider_x - sidebar_last
            if pixels[(x + 180 * scale), y + 3 * scale] != PANEL:
                continue
            if not all(pixels[divider_x, y + dy * scale] == DIVIDER for dy in range(CLIENT_H)):
                continue
            selected = y + (NAV_TOP + PAGE_INDEX[page] * ITEM_H + 14) * scale
            if pixels[x + 9 * scale, selected] == ACCENT:
                return x // scale, y // scale
    return None


def capture(image, output, ring3, scale, display_ring3):
    if not image.is_file():
        raise FileNotFoundError(image)
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    width, height = VIEWPORTS[scale]
    vga = ('-vga', 'none', '-device', f'VGA,vgamem_mb={8 * scale},xres={width},yres={height}')
    nova = Nova(str(image.resolve()), work=str(output), vga=vga, extra_args=RTC, boot_timeout=360)
    last_scene = -1

    def acknowledged(mark, page):
        nonlocal last_scene

        def event(tail):
            return next((m for m in ACK.finditer(tail) if m[1] == page and int(m[2]) > last_scene), None)

        tail = wait_serial(output, mark, f'Settings {page} Ring 3 ACK missing', event, 60)
        last_scene = int(event(tail)[2])
        print(f'PASS Settings {page} ACK for scene {last_scene}', flush=True)

    def grab(phase, page):
        nova.move_to(0, 0)
        path = output / f'{phase}.png'
        deadline = time.monotonic() + 25
        while time.monotonic() < deadline:
            nova.shot(str(path))
            pos = client_position(open_frame(path, scale), page, scale)
            if pos:
                print(f'PASS {phase}: Settings {page} client at {pos}', flush=True)
                return pos
            time.sleep(.25)
        raise AssertionError(f'Settings {page} was not visible')

    try:
        assert f'[GDI] {width}x{height} device, scale {scale}x' in serial_text(output)
        nova.qmp.key('alt', 'f4')
        if ring3:
            wait_serial(output, 0, 'initial Ring 3 presenter missing', lambda t: any(
                int(m['scale']) == scale for m in CLAIM.finditer(t)), 60)
        else:
            assert not CLAIM.search(serial_text(output)), 'baseline unexpectedly used the Ring 3 presenter'
        nova.move_to(0, 0)
        mark = len(serial_text(output))
        nova.qmp.key('meta_l')
        time.sleep(.7)
        nova.qmp.type('settings\n')
        if ring3:
            acknowledged(mark, 'System')
        x, y = grab('system', 'System')

        display_mark = len(serial_text(output))
        nova.click(x + 100, y + NAV_TOP + PAGE_INDEX['Display'] * ITEM_H + 14)
        wait_serial(output, display_mark, 'Settings did not open Display',
                    lambda s: '[SETTINGS] Page: Display' in s, 30)
        if ring3:
            if display_ring3:
                acknowledged(display_mark, 'Display')
            else:
                wait_serial(output, display_mark, 'Display did not defer to native', RELEASE.search, 60)
                print('PASS Display released to the native presenter', flush=True)
        display_position = grab('display', 'Display')
        assert display_position == (x, y)

        mark = len(serial_text(output))
        nova.click(x + 100, y + NAV_TOP + PAGE_INDEX['System'] * ITEM_H + 14)
        wait_serial(output, mark, 'Settings did not return to System',
                    lambda s: '[SETTINGS] Page: System' in s, 30)
        if ring3:
            acknowledged(mark, 'System')
            if display_ring3:
                assert not RELEASE.search(serial_text(output)[display_mark:]), 'Display interaction used native fallback'
        returned_position = grab('returned', 'System')
        assert returned_position == (x, y)
    finally:
        nova.close()


def compare(legacy, peer, scale):
    for phase in PHASES:
        page = 'Display' if phase == 'display' else 'System'
        a, b = [open_frame(d / f'{phase}.png', scale) for d in (legacy, peer)]
        pos = client_position(a, page, scale)
        assert pos and pos == client_position(b, page, scale), f'{phase} window geometry differs'
        x, y = pos
        diff = ImageChops.difference(a, b)
        for clock in CLOCKS[scale]:
            diff.paste((0, 0, 0), clock)
        if page == 'System':
            end = x + CLIENT_W - 28 - 16
            readings = ((end - 190, y + 246, end + 1, y + 266),
                        (end - 130, y + 346, end + 1, y + 366))
            for reading in readings:
                diff.paste((0, 0, 0), tuple(v * scale for v in reading))
        if box := diff.getbbox():
            diff.save(peer / f'{phase}-diff.png')
            raise AssertionError(f'{phase} RGB differs outside documented observations at {box}')
        print(f'PASS {phase}: exact RGB outside documented observations', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('legacy', 'ring3', 'compare'))
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--scale', type=int, choices=VIEWPORTS, default=1)
    parser.add_argument('--display-ring3', action='store_true', help='require Display to stay in Ring 3')
    args = parser.parse_args()
    if args.display_ring3 and args.action != 'ring3':
        parser.error('--display-ring3 applies only to the Ring 3 capture')
    if args.action == 'compare':
        compare(args.source, args.output, args.scale)
    else:
        capture(args.source, args.output, args.action == 'ring3', args.scale, args.display_ring3)


if __name__ == '__main__':
    main()
