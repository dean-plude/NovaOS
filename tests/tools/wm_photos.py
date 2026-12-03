#!/usr/bin/env python3
"""Capture stock Photos file and gallery frames on matched NovaOS builds.

    python3 tests/tools/wm_photos.py legacy LEGACY.img build/photos-legacy
    python3 tests/tools/wm_photos.py ring3 RING3.img build/photos-ring3
    python3 tests/tools/wm_photos.py compare build/photos-legacy build/photos-ring3

Capture uses QEMU on macOS, a read-only boot snapshot and a disposable data
disk. Use the same desktop settings for both images. The exact client and its
position must match. Add --whole-screen to compare the complete screenshots,
or --whole-screen --mask-clock to exclude only the workspace/tray clock fields.
"""

import argparse
from pathlib import Path
import re
import sys
import time

from PIL import ImageChops

from wm_scene import CLAIM, CLOCKS, RTC, ROOT, VIEWPORTS, open_frame, serial_text, wait_serial

sys.path.insert(0, str(ROOT / 'tools'))
from novarun import Nova

PHASES = ('file', 'gallery')
# Match the presenter report, emitted only after the frame ACK.
PHOTOS = re.compile(r'nova-wm: painted Photos (file|gallery) in Ring 3, scene (\d+)')
PANEL = (32, 32, 32)
LINE = (58, 58, 58)
GALLERY = (39, 39, 39)
CHECK_LIGHT = (56, 56, 56)
CHECK_DARK = (48, 48, 48)
CLIENT_WIDTH, CLIENT_HEIGHT = 760, 540
SEPARATOR = 43


def client_box(image, phase, scale):
    """Find the default Photos client by its toolbar divider and body edge."""
    framebuffer = image.load()
    width, height = image.size
    client_width = CLIENT_WIDTH * scale
    client_height = CLIENT_HEIGHT * scale
    divider = SEPARATOR * scale
    samples = (CHECK_LIGHT, CHECK_DARK) if phase == 'file' else (GALLERY, GALLERY)
    for y in range(divider, height - client_height + divider + 1, scale):
        x = 0
        while x <= width - client_width:
            if framebuffer[x, y] != LINE:
                x += scale
                continue
            end = x + scale
            while end < width and framebuffer[end, y] == LINE:
                end += scale
            if end - x == client_width and framebuffer[end - 2 * scale, y - 2 * scale] == PANEL:
                below = y + scale
                if (framebuffer[x + 2 * scale, below], framebuffer[x + 10 * scale, below]) == samples:
                    top = y - divider
                    return (x, top, x + client_width, top + client_height)
            x = end
    return None


def capture(image, output, ring3, scale):
    if not image.is_file():
        raise FileNotFoundError(image)
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    width, height = VIEWPORTS[scale]
    vga = ('-vga', 'none', '-device', f'VGA,vgamem_mb={8 * scale},xres={width},yres={height}')
    nova = Nova(str(image.resolve()), work=str(output), vga=vga, extra_args=RTC, boot_timeout=360)

    def save_frame(phase, mark):
        if ring3:
            def matching(tail):
                return next((m for m in PHOTOS.finditer(tail) if m[1].lower() == phase), None)

            tail = wait_serial(output, mark, f'Photos {phase} paint ACK missing', matching, 60)
            print(f'PASS Photos {phase} paint ACK for scene {matching(tail)[2]}', flush=True)

        nova.move_to(0, 0)
        path = output / f'{phase}.png'
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            nova.shot(str(path))
            found = client_box(open_frame(path, scale), phase, scale)
            if found:
                print(f'PASS Photos {phase} client at {found}', flush=True)
                return
            time.sleep(.25)
        raise AssertionError(f'Photos {phase} view was not visible in {path}')

    try:
        gdi = f'[GDI] {width}x{height} device, scale {scale}x -> {width // scale}x{height // scale} logical'
        assert gdi in serial_text(output), f'guest did not select {gdi}'
        if ring3:
            wait_serial(output, 0, 'Initial Ring 3 presenter missing', lambda t: any(
                int(m['scale']) == scale for m in CLAIM.finditer(t)), 60)
        mark = len(serial_text(output))
        response, ok = nova.run(r'start C:\Pictures\Sunset.png', 35)
        assert ok, response
        save_frame('file', mark)

        mark = len(serial_text(output))
        nova.qmp.key('esc')
        save_frame('gallery', mark)
        print('PASS Terminal launch and Escape returned to the stock Pictures gallery', flush=True)
    finally:
        nova.close()


def compare(baseline, candidate, scale, whole_screen, mask_clock):
    for phase in PHASES:
        standard, peer = [open_frame(d / f'{phase}.png', scale) for d in (baseline, candidate)]
        box = client_box(standard, phase, scale)
        assert box and client_box(peer, phase, scale) == box, f'{phase} placement or content changed'
        if not whole_screen:
            standard, peer = standard.crop(box), peer.crop(box)
        diff = ImageChops.difference(standard, peer)
        if mask_clock:
            for clock in CLOCKS[scale]:
                diff.paste((0, 0, 0), clock)
        if unequal := diff.getbbox():
            diff.save(candidate / f'{phase}-diff.png')
            raise AssertionError(f'{phase} RGB differs at {unequal}')
        print(f'PASS Photos {phase}: pixel-identical RGB', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('legacy', 'ring3', 'compare'))
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--scale', type=int, choices=VIEWPORTS, default=1)
    parser.add_argument('--whole-screen', action='store_true')
    parser.add_argument('--mask-clock', action='store_true')
    args = parser.parse_args()
    if args.mask_clock and not args.whole_screen:
        parser.error('--mask-clock requires --whole-screen')
    if args.action == 'compare':
        compare(args.source, args.output, args.scale, args.whole_screen, args.mask_clock)
    else:
        capture(args.source, args.output, args.action == 'ring3', args.scale)


if __name__ == '__main__':
    main()
