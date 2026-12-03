#!/usr/bin/env python3
"""Verify stock wallpaper and theme interactions against matched NovaOS images.

    python3 tests/tools/wm_settings_background.py legacy LEGACY.img build/bg-legacy
    python3 tests/tools/wm_settings_background.py ring3 RING3.img build/bg-ring3
    python3 tests/tools/wm_settings_background.py compare build/bg-legacy build/bg-ring3

Add --scale 2 to both captures and comparison for the 2x fixture.
Each guest uses its stock Aurora image, a Sunset theme transition, and
the first installed PNG. The full desktop compares outside the clocks.
"""

import argparse
from pathlib import Path
import re
import time

from PIL import Image, ImageChops

from wm_scene import CLAIM, CLOCKS, RTC, VIEWPORTS, Nova, open_frame, serial_text, wait_serial
from wm_settings_display import ACCENT, ACK, CLIENT_W, ITEM_H, NAV_TOP, PAGE_INDEX, PANEL_W, client_position

BACKGROUND_ACK = re.compile(r'nova-wm: painted Settings Background theme (\d+), adopted (\d+), '
                            r'picture (\d+), scene (\d+)')
PERSONALIZATION = 'Personalization'
PAGE_INDEX[PERSONALIZATION] = 4
AURORA, SUNSET = 3, 0
STOCK_PICTURE_COUNT = 9
SLOT_FIRST, SLOT_DEFAULT = 1, 2
VIEW_X, VIEW_Y = PANEL_W + 28, 72
CARD_W = (CLIENT_W - PANEL_W - 56 - 3 * 12) // 4
CARD_STEP = CARD_W + 12
THEME_Y = VIEW_Y + 32 + 16 + 26
PICTURE_Y = THEME_Y + 96 + 30 + 22 + 26
PICTURE_STEP_Y = CARD_W * 9 // 16 + 42
PHASES = ('aurora', 'sunset', 'picture')


def theme_rect(theme):
    return VIEW_X + theme * CARD_STEP, THEME_Y


def picture_rect(slot):
    index = slot - 1
    return VIEW_X + (index % 4) * CARD_STEP, PICTURE_Y + (index // 4) * PICTURE_STEP_Y


def frame_crop(frame, pos, box, scale):
    x, y = pos
    l, t, r, b = box
    return frame.crop(tuple(v * scale for v in (x + l, y + t, x + r, y + b)))


def selected_card(frame, pos, card, scale):
    x, y = card
    px, py = (pos[0] + x + CARD_W // 2) * scale, (pos[1] + y) * scale
    return any(frame.getpixel((px, py + dy)) == ACCENT for dy in range(2 * scale))


def thumbnails_ready(frame, pos, scale):
    for slot in range(1, STOCK_PICTURE_COUNT + 1):
        x, y = picture_rect(slot)
        sample = frame_crop(frame, pos, (x + 16, y + 10, x + 28, y + 15), scale)
        if not ImageChops.difference(sample, Image.new('RGB', sample.size, (58, 58, 58))).getbbox():
            return False
    return True


def aurora_preview(frame, pos, scale):
    x, y = theme_rect(AURORA)
    return frame_crop(frame, pos, (x + 15, y + 12, x + CARD_W - 18, y + 52), scale)


def capture(image, output, ring3, scale):
    if not image.is_file():
        raise FileNotFoundError(image)
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    width, height = VIEWPORTS[scale]
    vga = ('-vga', 'none', '-device', f'VGA,vgamem_mb={8 * scale},xres={width},yres={height}')
    nova = Nova(str(image.resolve()), work=str(output), vga=vga, extra_args=RTC, boot_timeout=360)
    last_scene = 0

    def ack(mark, theme, picture, later_than=0):
        nonlocal last_scene

        def event(tail):
            return next((m for m in BACKGROUND_ACK.finditer(tail)
                         if int(m[1]) == theme and int(m[2]) > later_than and
                         int(m[3]) == picture and int(m[4]) > last_scene), None)

        tail = wait_serial(output, mark, f'Background ACK missing for theme={theme}, picture={picture}', event, 90)
        matched = event(tail)
        last_scene = int(matched[4])
        adoption = int(matched[2])
        print(f'PASS Background ACK scene {last_scene}, theme {theme}, adoption {adoption}, picture {picture}',
              flush=True)
        return adoption

    def grab(phase, page, theme=None, picture=None, prior_preview=None):
        nova.move_to(0, 0)
        time.sleep(.85)
        path = output / f'{phase}.png'
        deadline = time.monotonic() + 55
        while time.monotonic() < deadline:
            nova.shot(str(path))
            frame = open_frame(path, scale)
            pos = client_position(frame, page, scale)
            if pos and (theme is None or
                        (selected_card(frame, pos, theme_rect(theme), scale) and thumbnails_ready(frame, pos, scale))):
                preview = None if theme is None else aurora_preview(frame, pos, scale)
                if (picture is None or selected_card(frame, pos, picture_rect(picture), scale)) and (
                        prior_preview is None or ImageChops.difference(prior_preview, preview).getbbox()):
                    print(f'PASS {phase}: selected page and wallpaper visible at {pos}', flush=True)
                    return pos, preview
            time.sleep(.25)
        raise AssertionError(f'{phase}: expected Settings surface did not settle')

    try:
        assert f'[GDI] {width}x{height} device, scale {scale}x' in serial_text(output)
        nova.qmp.key('alt', 'f4')
        if ring3:
            wait_serial(output, 0, 'initial Ring 3 presenter missing', lambda t: any(
                int(m['scale']) == scale for m in CLAIM.finditer(t)), 60)
        else:
            assert not CLAIM.search(serial_text(output)), 'baseline unexpectedly used the Ring 3 presenter'
        mark = len(serial_text(output))
        nova.qmp.key('meta_l')
        time.sleep(.7)
        nova.qmp.type('settings\n')
        if ring3:
            wait_serial(output, mark, 'Settings System Ring 3 ACK missing',
                        lambda t: any(m[1] == 'System' for m in ACK.finditer(t)), 60)
        (x, y), _ = grab('system', 'System')

        mark = len(serial_text(output))
        nova.click(x + 100, y + NAV_TOP + PAGE_INDEX[PERSONALIZATION] * ITEM_H + 14)
        wait_serial(output, mark, 'Settings did not open Personalization',
                    lambda t: '[SETTINGS] Page: Personalization' in t)
        adoption = ack(mark, AURORA, SLOT_DEFAULT) if ring3 else 0
        pos, default_preview = grab('aurora', PERSONALIZATION, AURORA, SLOT_DEFAULT)
        assert pos == (x, y)

        tx, ty = theme_rect(SUNSET)
        mark = len(serial_text(output))
        nova.click(x + tx + CARD_W // 2, y + ty + 32)
        if ring3:
            sunset_adoption = ack(mark, SUNSET, 0)
            assert sunset_adoption == adoption
        pos, _ = grab('sunset', PERSONALIZATION, SUNSET)
        assert pos == (x, y)

        px, py = picture_rect(SLOT_FIRST)
        mark = len(serial_text(output))
        nova.click(x + px + 28, y + py + 25)
        if ring3:
            ack(mark, AURORA, SLOT_FIRST, later_than=adoption)
        pos, _ = grab('picture', PERSONALIZATION, AURORA, SLOT_FIRST, default_preview)
        assert pos == (x, y)
    finally:
        nova.close()


def compare(legacy, peer, scale):
    for phase in PHASES:
        a, b = [open_frame(d / f'{phase}.png', scale) for d in (legacy, peer)]
        pos = client_position(a, PERSONALIZATION, scale)
        assert pos and pos == client_position(b, PERSONALIZATION, scale), f'{phase}: geometry differs'
        diff = ImageChops.difference(a, b)
        for clock in CLOCKS[scale]:
            diff.paste((0, 0, 0), clock)
        if box := diff.getbbox():
            diff.save(peer / f'{phase}-diff.png')
            raise AssertionError(f'{phase}: RGB differs outside clock text at {box}')
        print(f'PASS {phase}: exact RGB outside clock text', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('legacy', 'ring3', 'compare'))
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--scale', type=int, choices=VIEWPORTS, default=1)
    args = parser.parse_args()
    if args.action == 'compare':
        compare(args.source, args.output, args.scale)
    else:
        capture(args.source, args.output, args.action == 'ring3', args.scale)


if __name__ == '__main__':
    main()
