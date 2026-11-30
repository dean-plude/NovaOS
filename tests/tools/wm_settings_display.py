#!/usr/bin/env python3
"""Compare System, Display or Sound, and returned System on matched images.

    python3 tests/tools/wm_settings_display.py legacy LEGACY.img build/settings-legacy
    python3 tests/tools/wm_settings_display.py ring3 RING3.img build/settings-ring3 --display-ring3
    python3 tests/tools/wm_settings_display.py compare build/settings-legacy build/settings-ring3
    python3 tests/tools/wm_settings_display.py ring3 RING3.img build/settings-sound --page Sound

Capture uses macOS-native QEMU and a disposable NovaOS data disk. Omit
--display-ring3 to verify the earlier stage's native Display fallback.
Only the clocks and System's live memory/uptime readings may vary.
Sound uses QEMU HD Audio with a silent host backend.
"""

import argparse
from pathlib import Path
import re
import time

from PIL import ImageChops

from wm_scene import CLAIM, CLOCKS, RELEASE, RTC, VIEWPORTS, Nova, open_frame, serial_text, wait_serial

ACK = re.compile(r'nova-wm: painted Settings (System|Display|Sound|Storage|About|Time & language) in Ring 3, scene (\d+)')
CLIENT_W, CLIENT_H = 860, 580
PANEL_W, NAV_TOP, ITEM_H = 200, 104, 36
DIVIDER, PANEL, ACCENT = (58, 58, 58), (32, 32, 32), (76, 194, 255)
PAGE_INDEX = {'System': 0, 'Display': 2, 'Sound': 3, 'Storage': 6, 'Time & language': 11, 'About': 13}
SOUND_AUDIO = ('-audiodev', 'none,id=wm_audio',
               '-device', 'intel-hda', '-device', 'hda-micro,audiodev=wm_audio')


def navigation_y(page):
    y = NAV_TOP + PAGE_INDEX[page] * ITEM_H + 14
    if page == 'About':
        nav_height = (PAGE_INDEX[page] + 1) * ITEM_H + 8
        y -= nav_height - (CLIENT_H - NAV_TOP)
    return y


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
            selected = y + navigation_y(page) * scale
            if pixels[x + 9 * scale, selected] == ACCENT:
                return x // scale, y // scale
    return None


def capture(image, output, ring3, scale, display_ring3, page='Display'):
    if not image.is_file():
        raise FileNotFoundError(image)
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    width, height = VIEWPORTS[scale]
    vga = ('-vga', 'none', '-device', f'VGA,vgamem_mb={8 * scale},xres={width},yres={height}')
    extra = [*RTC, *SOUND_AUDIO] if page == 'Sound' else RTC
    nova = Nova(str(image.resolve()), work=str(output), vga=vga, extra_args=extra, boot_timeout=360)
    last_scene = -1
    peer_page = display_ring3 or page in ('Sound', 'About', 'Time & language')

    def acknowledged(mark, page):
        nonlocal last_scene

        def event(tail):
            return next((m for m in ACK.finditer(tail) if m[1] == page and int(m[2]) > last_scene), None)

        tail = wait_serial(output, mark, f'Settings {page} Ring 3 ACK missing', event, 60)
        last_scene = int(event(tail)[2])
        print(f'PASS Settings {page} ACK for scene {last_scene}', flush=True)

    def grab(phase, page, sample=None):
        nova.move_to(0, 0)
        path = output / f'{phase}.png'
        deadline = time.monotonic() + 25
        while time.monotonic() < deadline:
            nova.shot(str(path))
            image = open_frame(path, scale)
            pos = client_position(image, page, scale)
            if pos and (sample is None or image.getpixel(tuple((p + d) * scale for p, d in zip(pos, sample))) == ACCENT):
                print(f'PASS {phase}: Settings {page} client at {pos}', flush=True)
                return pos
            time.sleep(.25)
        raise AssertionError(f'Settings {page} was not visible')

    try:
        assert f'[GDI] {width}x{height} device, scale {scale}x' in serial_text(output)
        if page == 'Sound':
            wait_serial(output, 0, 'the test HD Audio input and output were not registered',
                        lambda t: '[AUDIO] Playing on ' in t and '[AUDIO] Recording from ' in t, 30)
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

        if page == 'About':
            nova.wheel(x + 100, y + 250, 3)
        page_mark = len(serial_text(output))
        nova.click(x + 100, y + navigation_y(page))
        wait_serial(output, page_mark, f'Settings did not open {page}',
                    lambda s: f'[SETTINGS] Page: {page}' in s, 30)
        if ring3:
            if peer_page:
                acknowledged(page_mark, page)
            else:
                wait_serial(output, page_mark, f'{page} did not defer to native', RELEASE.search, 60)
                print(f'PASS {page} released to the native presenter', flush=True)
        assert grab(page.lower(), page) == (x, y)
        if page == 'Time & language':
            # The second format chip selects en-GB in the stock registry.
            chip = (PANEL_W + 28 + 184 + 8 + 12, 72 + 242 + 6)
            changed = len(serial_text(output))
            nova.click(x + chip[0], y + chip[1])
            wait_serial(output, changed, 'regional format change was not applied',
                        lambda s: any('en-GB' in line for line in s.splitlines() if 'intl.exe' in line), 30)
            assert grab('time-format-changed', page, chip) == (x, y)

        if page == 'About':
            nova.wheel(x + 100, y + 250, -3)
        mark = len(serial_text(output))
        nova.click(x + 100, y + navigation_y('System'))
        wait_serial(output, mark, 'Settings did not return to System',
                    lambda s: '[SETTINGS] Page: System' in s, 30)
        if ring3:
            acknowledged(mark, 'System')
            if peer_page:
                assert not RELEASE.search(serial_text(output)[page_mark:]), f'{page} interaction used native fallback'
        returned_position = grab('returned', 'System')
        assert returned_position == (x, y)
    finally:
        nova.close()


def compare(legacy, peer, scale, selected='Display'):
    phases = [('system', 'System'), (selected.lower(), selected)]
    if selected == 'Time & language':
        phases.append(('time-format-changed', selected))
    phases.append(('returned', 'System'))
    for phase, page in phases:
        a, b = [open_frame(d / f'{phase}.png', scale) for d in (legacy, peer)]
        pos = client_position(a, page, scale)
        assert pos and pos == client_position(b, page, scale), f'{phase} window geometry differs'
        x, y = pos
        diff = ImageChops.difference(a, b)
        for clock in CLOCKS[scale]:
            diff.paste((0, 0, 0), clock)
        end = x + CLIENT_W - 28 - 16
        readings = ()
        if page == 'System':
            readings = ((end - 190, y + 246, end + 1, y + 266),
                        (end - 130, y + 346, end + 1, y + 366))
        elif page == 'Storage':
            start = x + PANEL_W + 28 + 16
            readings = ((start - 1, y + 109, start + 210, y + 128),
                        (start, y + 138, end, y + 146))
        for reading in readings:
            diff.paste((0, 0, 0), tuple(v * scale for v in reading))
        if box := diff.getbbox():
            diff.save(peer / f'{phase}-diff.png')
            raise AssertionError(f'{phase} RGB differs outside documented observations at {box}')
        print(f'PASS {phase}: exact RGB outside documented observations', flush=True)


def main(page="Display", description=__doc__):
    parser = argparse.ArgumentParser(description=description, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('legacy', 'ring3', 'compare'))
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--scale', type=int, choices=VIEWPORTS, default=1)
    parser.add_argument('--display-ring3', action='store_true', help='require Display to stay in Ring 3')
    parser.add_argument('--storage-ring3', action='store_true', help='require Storage to stay in Ring 3')
    parser.add_argument('--page', choices=tuple(PAGE_INDEX)[1:], default=page)
    args = parser.parse_args()
    if args.display_ring3 and (args.action != 'ring3' or args.page != 'Display'):
        parser.error('--display-ring3 applies only to the Ring 3 Display capture')
    if args.storage_ring3 and (args.action != 'ring3' or args.page != 'Storage'):
        parser.error('--storage-ring3 applies only to the Ring 3 Storage capture')
    if args.action == 'compare':
        compare(args.source, args.output, args.scale, args.page)
    else:
        capture(args.source, args.output, args.action == 'ring3', args.scale,
                args.display_ring3 or args.storage_ring3, args.page)


if __name__ == '__main__':
    main()
