#!/usr/bin/env python3
"""Optional M3 RGB parity test using matched NovaOS builds and one QEMU at a time.

    python3 tests/tools/wm_scene.py capture legacy LEGACY.img build/wm-legacy
    python3 tests/tools/wm_scene.py capture ring3 RING3.img build/wm-ring3
    python3 tests/tools/wm_scene.py compare build/wm-legacy build/wm-ring3

Use the same source and desktop settings for both images, enabling the Ring 3
scene presenter only in RING3.img. Capture needs Pillow, both MinGW GCC targets,
and the QEMU/OVMF setup used by tools/novarun.py. It uses disposable data disks.
Add --scale 2 to both captures and the comparison for 2560x1600 at 2x.
"""

import argparse
from pathlib import Path
import re
import subprocess
import sys
import time

from PIL import Image, ImageChops

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
from novarun import Nova

VIEWPORTS = {1: (1920, 1080), 2: (2560, 1600)}
# Clock text in the workspace and the tray. At 2x these are the bounds of
# changing coverage across all clock strings in the 2x device fonts.
CLOCKS = {
    1: ((26, 63, 150, 86), (1823, 1023, 1897, 1037)),
    2: ((57, 130, 275, 166), (2383, 1490, 2503, 1510)),
}
RTC = ('-rtc', 'base=2026-11-30T10:00:00,clock=vm')
CLAIM = re.compile(r'\[WM SCENE\] Ring 3 presenter PID \d+ generation \d+ '
                   r'(\d+)x(\d+) scale (?P<scale>\d+)')
RELEASE = re.compile(r'\[WM SCENE\] released generation \d+')
PRESENTER_EVENT = re.compile(f'{CLAIM.pattern}|{RELEASE.pattern}')
COMPOSED = re.compile(r'nova-wm: composed 2 Win32 windows, (?:full|partial), scene \d+')
PARTIAL = re.compile(r'nova-wm: composed 2 Win32 windows, partial, scene \d+')
VIRTIO_RECEIPT = re.compile(r'\[WM VIRTIO\] (full|partial) transfer and flush verified epoch \d+ '
                            r'allocation \d+ binding \d+ rect \d+ \d+ \d+ \d+')
CLIENT = re.compile(r'\[UM\] Started wmscene(32|64)\.exe \(PID \d+\)')
BACK = (25, 100, 195)
BACK_ACCENT = (215, 75, 90)
FRONT = (60, 180, 80)
FRONT_ACCENT = (235, 200, 60)
REPAINT_COLOR = (148, 48, 217)
INITIAL = (((290, 310), BACK), ((280, 215), BACK_ACCENT),
           ((590, 410), FRONT), ((460, 325), FRONT_ACCENT))
MOVED = (((290, 310), BACK), ((460, 325), BACK),
         ((620, 410), FRONT_ACCENT), ((850, 475), FRONT))
RESIZE_EDGE = (1125, 700)
# Repaint fixture patch relative to the moved client origin at (566, 372).
REPAINT_BOX = (786, 502, 818, 526)
RESIZED = (*MOVED, (RESIZE_EDGE, FRONT))
SAMPLES = {
    'two-clients': INITIAL,
    'moved': MOVED,
    'resized': RESIZED,
    'repainted': RESIZED,
}
POPUP_SAMPLES = {
    'popup': (*(sample for sample in RESIZED if sample[0] != (850, 475)),
              ((850, 475), (70, 55, 210)), ((845, 530), (70, 55, 210))),
    'popup-dismissed': (*RESIZED, ((845, 530), FRONT)),
}


def build_fixture(output):
    source = Path(__file__).with_name('fixtures') / 'wm-scene-client.c'
    puts = []
    for bits, target in ((64, 'x86_64'), (32, 'i686')):
        name = f'wmscene{bits}.exe'
        binary = output / name
        subprocess.run([f'{target}-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall',
                        '-Wextra', '-Werror', str(source), '-o', str(binary),
                        '-luser32', '-lgdi32'], check=True)
        puts.append((str(binary), fr'C:\Tests\{name}'))
    return puts


def serial_text(output):
    return (output / 'serial.log').read_text(encoding='latin1')


def wait_serial(output, start, message, predicate, timeout=45):
    deadline = time.monotonic() + timeout
    tail = ''
    while time.monotonic() < deadline:
        tail = serial_text(output)[start:]
        if predicate(tail):
            return tail
        time.sleep(0.25)
    raise RuntimeError(f'{message}\n{tail[-2500:]}')


def open_frame(path, scale):
    size = VIEWPORTS[scale]
    with Image.open(path) as image:
        if image.size != size:
            raise AssertionError(f'{path}: invalid viewport {image.size}, expected {size}')
        return image.convert('RGB')


def diff_rgb(a, b, scale):
    diff = ImageChops.difference(a, b)
    for box in CLOCKS[scale]:
        diff.paste((0, 0, 0), box)
    return diff


def repaint_box(scale):
    return tuple(coordinate * scale for coordinate in REPAINT_BOX)


def sample_error(image, phase, scale):
    samples = SAMPLES.get(phase) or POPUP_SAMPLES[phase]
    for (x, y), expected in samples:
        for py in range(y * scale, (y + 1) * scale):
            for px in range(x * scale, (x + 1) * scale):
                actual = image.getpixel((px, py))
                if actual != expected:
                    return f'{phase} at device ({px}, {py}): got {actual}, expected {expected}'
    edge = tuple(coordinate * scale for coordinate in RESIZE_EDGE)
    if phase == 'moved' and image.getpixel(edge) == FRONT:
        return f'{phase} at device {edge}: front already covers the resize sample'
    if phase in ('resized', 'repainted'):
        expected = FRONT if phase == 'resized' else REPAINT_COLOR
        box = repaint_box(scale)
        if image.crop(box).getextrema() != tuple((channel, channel) for channel in expected):
            return f'{phase}: device rectangle {box} is not uniformly {expected}'
    return None


def verify_repaint(output, scale):
    before = open_frame(output / 'resized.png', scale)
    after = open_frame(output / 'repainted.png', scale)
    diff = diff_rgb(before, after, scale)
    diff.paste((0, 0, 0), repaint_box(scale))
    box = diff.getbbox()
    if box is not None:
        diff.save(output / 'repaint-outside-diff.png')
        raise AssertionError(f'repaint changed pixels outside the patch at {box}')


def capture_frame(nova, output, phase, scale):
    """Wait until the recipe's exact client pixels and the rest of the scene settle."""
    path = output / f'{phase}.png'
    previous = None
    error = None
    deadline = time.monotonic() + 35
    while time.monotonic() < deadline:
        nova.shot(str(path))
        image = open_frame(path, scale)
        error = sample_error(image, phase, scale)
        if error:
            previous = None
        else:
            if previous is not None and diff_rgb(previous, image, scale).getbbox() is None:
                print(f'{phase}: exact client samples and stable RGB frame at {scale}x', flush=True)
                return
            previous = image
        time.sleep(0.6)
    raise AssertionError(error or f'{phase}: image never stabilized')


def active_claim(log, start=0):
    events = list(PRESENTER_EVENT.finditer(log, start))
    if events and events[-1].group('scale') is not None:
        return events[-1]
    return None


def composed_both(log, start):
    claim = active_claim(log)
    return claim and COMPOSED.search(log, max(start, claim.end()))


def check_presenter(presenter, log, phase, scale):
    if presenter == 'legacy':
        if CLAIM.search(log):
            raise AssertionError('legacy image unexpectedly used a Ring 3 presenter')
        return
    claim = active_claim(log)
    if not claim:
        raise AssertionError(f'{phase}: Ring 3 did not hold the scene')
    if tuple(map(int, claim.groups())) != (*VIEWPORTS[scale], scale):
        raise AssertionError(f'{phase}: unexpected presenter mode: {claim.group()}')


def capture_snap_preview(nova, output, presenter, scale):
    point = (35 * scale, 700 * scale)
    nova.shot(str(output / 'before-snap.png'))
    before = open_frame(output / 'before-snap.png', scale).getpixel(point)
    nova.move_to(630, 355)
    nova.hmp('mouse_button 1')
    try:
        mark = len(serial_text(output))
        nova.move_to(1, 355)
        if presenter == 'ring3':
            ack = re.compile(r'nova-wm: snap preview painted in Ring 3, scene \d+')
            wait_serial(output, mark, 'snap preview ACK missing', ack.search, 60)
        path = output / 'snap-preview.png'
        deadline = time.monotonic() + 20
        previous = None
        while time.monotonic() < deadline:
            nova.shot(str(path))
            image = open_frame(path, scale)
            if image.getpixel(point) != before:
                if previous is not None and diff_rgb(previous, image, scale).getbbox() is None:
                    break
                previous = image
            time.sleep(.35)
        else:
            raise AssertionError('snap preview pixels did not settle')
        after_drag = len(serial_text(output))
    finally:
        nova.hmp('mouse_button 0')

    if presenter == 'ring3':
        ack = re.compile(r'nova-wm: snap preview cleared in Ring 3, scene \d+')
        wait_serial(output, after_drag, 'clear of snap preview was not acknowledged', ack.search, 60)
        if RELEASE.search(serial_text(output)[mark:]):
            raise AssertionError('snap preview interrupted the presenter')
    print('snap preview: stable drawn pixels and mouse released', flush=True)


def capture(args):
    if not args.image.is_file():
        raise FileNotFoundError(args.image)
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    puts = build_fixture(output)
    scale = args.scale
    w, h = VIEWPORTS[scale]
    device = 'virtio-vga,id=gpu,max_outputs=2' if args.virtio_2d else f'VGA,vgamem_mb={8 * scale}'
    vga = ('-vga', 'none', '-device', f'{device},xres={w},yres={h}')
    nova = Nova(str(args.image.resolve()), work=str(output), puts=puts, vga=vga,
                extra_args=RTC, boot_timeout=360)
    try:
        mode = f'[GDI] {w}x{h} device, scale {scale}x -> {w // scale}x{h // scale} logical'
        if mode not in serial_text(output):
            raise AssertionError(f'guest did not select {mode}')
        if args.require_terminal_release and not RELEASE.search(serial_text(output)):
            raise AssertionError('opening the native Terminal did not log a scene release')
        start = len(serial_text(output))
        log, ok = nova.run(r'start C:\Tests\wmscene64.exe pair', 35)
        if not ok:
            raise RuntimeError(f'fixture launcher did not complete\n{log}')
        nova.qmp.key('alt', 'f4')
        nova.move_to(0, 0)
        tail = wait_serial(
            output, start, 'both Win32 client fixtures did not paint',
            lambda text: all(f'WM scene fixture {side} painted' in text for side in ('back', 'front')),
        )
        if set(CLIENT.findall(tail)) != {'32', '64'}:
            raise AssertionError('missing x64 or WoW64 x86 process start')
        if args.presenter == 'ring3':
            log = wait_serial(
                output, 0, 'Ring 3 did not compose both clients with an active claim',
                lambda log: composed_both(log, start),
            )
            print(active_claim(log).group(), flush=True)
            print(composed_both(log, start).group(), flush=True)
        capture_frame(nova, output, 'two-clients', scale)
        check_presenter(args.presenter, serial_text(output), 'two-clients', scale)
        for key, phase in (('f6', 'moved'), ('f7', 'resized')):
            mark = len(serial_text(output))
            nova.qmp.key(key)
            wait_serial(output, mark, f'fixture did not report {phase}',
                        lambda text: f'WM scene fixture {phase}' in text)
            capture_frame(nova, output, phase, scale)
            check_presenter(args.presenter, serial_text(output), phase, scale)
        mark = len(serial_text(output))
        nova.qmp.key('f8')
        requested = 'WM scene fixture repaint requested'
        wait_serial(output, mark, 'fixture did not complete the small repaint',
                    lambda text: requested in text and 'WM scene fixture repainted' in text)
        capture_frame(nova, output, 'repainted', scale)
        verify_repaint(output, scale)
        if args.presenter == 'ring3':
            tail = wait_serial(output, mark, 'repaint did not receive a two-client partial ACK',
                               lambda text: requested in text and
                               PARTIAL.search(text, text.index(requested)))
            print(PARTIAL.search(tail, tail.index(requested)).group(), flush=True)
        check_presenter(args.presenter, serial_text(output), 'repainted', scale)
        if args.virtio_2d and args.presenter == 'ring3':
            receipts = list(VIRTIO_RECEIPT.finditer(serial_text(output)))
            if {event[1] for event in receipts} != {'full', 'partial'}:
                raise AssertionError('missing verified full or partial VirtIO scene upload')
            for event in receipts:
                print(event.group(), flush=True)
        print('repainted: all pixels outside the patch and clocks match the resized frame')
        if args.popup:
            for key, phase, lifecycle, count in (
                ('f2', 'popup', 'opened', 3),
                ('f3', 'popup-dismissed', 'closed', 2),
            ):
                mark = len(serial_text(output))
                nova.qmp.key(key)
                wait_serial(output, mark, f'popup did not report {lifecycle}',
                            lambda text: f'WM scene fixture popup {lifecycle}' in text)
                if args.presenter == 'ring3':
                    ack = re.compile(rf'nova-wm: composed {count} Win32 windows, (?:full|partial), scene \d+')
                    tail = wait_serial(output, mark, f'{phase}: missing scene ACK', ack.search)
                    if RELEASE.search(tail):
                        raise AssertionError(f'{phase}: popup switched to native composition')
                capture_frame(nova, output, phase, scale)
                check_presenter(args.presenter, serial_text(output), phase, scale)
        if args.snap_preview:
            capture_snap_preview(nova, output, args.presenter, scale)
    finally:
        nova.close()


def compare(expected, actual, scale, popup=False, snap_preview=False):
    mismatches = []
    phases = (*SAMPLES, *POPUP_SAMPLES) if popup else SAMPLES
    for phase in phases:
        a, b = (open_frame(path / f'{phase}.png', scale) for path in (expected, actual))
        for label, image in (('legacy', a), ('Ring 3', b)):
            error = sample_error(image, phase, scale)
            if error:
                raise AssertionError(f'{label} {error}')
        diff = diff_rgb(a, b, scale)
        box = diff.getbbox()
        if box is None:
            print(f'{phase}: 0 RGB differences outside the two clock masks')
            continue
        mismatches.append(phase)
        path = actual / f'{phase}-diff.png'
        diff.save(path)
        r, g, b = diff.split()
        count = diff.width * diff.height - ImageChops.lighter(ImageChops.lighter(r, g), b).histogram()[0]
        print(f'{phase}: {count} differing pixels at {box}; see {path}', file=sys.stderr)
    if mismatches:
        raise AssertionError(f'RGB parity failed for {", ".join(mismatches)}')
    for output in (expected, actual):
        verify_repaint(output, scale)
    if snap_preview:
        a, b = (open_frame(path / 'snap-preview.png', scale) for path in (expected, actual))
        difference = diff_rgb(a, b, scale)
        if difference.getbbox():
            difference.save(actual / 'snap-preview-diff.png')
            raise AssertionError(f'snap preview RGB differs at {difference.getbbox()}')
        print('snap preview: exact RGB outside the two clock masks')


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    actions = parser.add_subparsers(dest='action', required=True)
    viewport = argparse.ArgumentParser(add_help=False)
    viewport.add_argument('--scale', type=int, choices=VIEWPORTS, default=1,
                          help='1 = 1920x1080 (default), 2 = 2560x1600')
    run = actions.add_parser('capture', parents=[viewport], help='boot and record one NovaOS build')
    run.add_argument('presenter', choices=('legacy', 'ring3'))
    run.add_argument('image', type=Path)
    run.add_argument('output', type=Path)
    run.add_argument('--virtio-2d', action='store_true',
                     help='one active RAM-backed VirtIO primary, with scene upload receipts in Ring 3')
    run.add_argument('--require-terminal-release', action='store_true',
                     help='require a release message while Nova opens the native Terminal')
    run.add_argument('--popup', action='store_true', help='include an owned Win32 popup and its dismissal')
    run.add_argument('--snap-preview', action='store_true', help='include a held window drag at the left edge')
    check = actions.add_parser('compare', parents=[viewport], help='compare the captured full RGB scenes')
    check.add_argument('legacy', type=Path)
    check.add_argument('ring3', type=Path)
    check.add_argument('--popup', action='store_true')
    check.add_argument('--snap-preview', action='store_true')
    args = parser.parse_args()
    if args.action == 'capture':
        capture(args)
    else:
        compare(args.legacy, args.ring3, args.scale, args.popup, args.snap_preview)


if __name__ == '__main__':
    main()
