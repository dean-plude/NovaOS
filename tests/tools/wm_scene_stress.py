#!/usr/bin/env python3
"""Bounded Ring 3 Win32 lifecycle replay. Run separately for each ABI.

    python3 tests/tools/wm_scene_stress.py build build/wm-stress-bin
    python3 tests/tools/wm_scene_stress.py capture SCENE.img build/wm-stress64 --bits 64
    python3 tests/tools/wm_scene_stress.py capture SCENE.img build/wm-stress32 --bits 32

The guard stays alive in the same process across all batches. The default
workload creates and destroys 80 test windows per run, including held pairs.
The peer counts are acknowledged Win32 windows, and QMP verifies their
color, overlap, extension after resize, and background repair after removal.
Optional guest timings are written independently of correctness assertions.
"""

import argparse
import json
from pathlib import Path
import re
import subprocess
import time

from PIL import ImageChops

from wm_scene import Nova, RTC, VIEWPORTS, active_claim, open_frame, serial_text, wait_serial

COMMITTED = re.compile(r'nova-wm: composed (\d+) Win32 windows, (?:full|partial), scene (\d+)')
METRIC = re.compile(r'WMSTRESS PERF batch=(\d+) churn_ms=(\d+)')
GUARD = ((1350, 230), (118, 53, 147))
PAIR_AREA = (206, 113, 1080, 750)


def build_fixtures(output):
    source = Path(__file__).with_name('fixtures') / 'wm-scene-stress.c'
    images = {}
    for bits, target in ((64, 'x86_64'), (32, 'i686')):
        path = output / f'wmstress{bits}.exe'
        subprocess.run([f'{target}-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall',
                        '-Wextra', '-Werror', str(source), '-o', str(path),
                        '-luser32', '-lgdi32'], check=True)
        images[bits] = path
    return images


def latest_count(log):
    claim = active_claim(log)
    if claim is None or tuple(map(int, claim.groups())) != (*VIEWPORTS[1], 1):
        return None
    acks = list(COMMITTED.finditer(log, claim.end()))
    return acks[-1] if acks else None


def require_count(output, since, count):
    def ready(log):
        ack = latest_count(log)
        return ack is not None and ack.start() >= since and int(ack[1]) == count

    log = wait_serial(output, 0, f'no fresh committed {count}-window scene',
                      lambda text: 'WMSTRESS ERROR' in text[since:] or ready(text), timeout=60)
    if not ready(log):
        raise AssertionError(log[since:][-2500:])
    ack = latest_count(log)
    print(ack.group(), flush=True)
    return ack


def command(nova, output, key, marker):
    since = len(serial_text(output))
    nova.qmp.key('ctrl', 'shift', key)
    tail = wait_serial(output, since, f'fixture did not report {marker!r}',
                       lambda text: marker in text or 'WMSTRESS ERROR' in text, timeout=90)
    if 'WMSTRESS ERROR' in tail:
        raise AssertionError(tail[-2500:])
    return since


def samples(batch, resized):
    back = (90, 31 + 7 * batch, 211) if resized else (40 + 7 * batch, 90, 191)
    front = (160 + 7 * batch, 24, 94) if resized else (51, 131 + 8 * batch, 62)
    pixels = (GUARD, ((290, 300), back), ((500, 340), front), ((850, 490), front))
    if resized:
        return (*pixels, ((290, 552), back), ((950, 575), front))
    return pixels


def capture(nova, output, name, count, expected=(), background=None, forbid=()):
    path = output / f'{name}.png'
    deadline = time.monotonic() + 35
    image = None
    while time.monotonic() < deadline:
        nova.shot(str(path))
        image = open_frame(path, 1)
        ack = latest_count(serial_text(output))
        if ack is not None and int(ack[1]) == count:
            if all(image.getpixel(point) == rgb for point, rgb in expected) and all(
                    image.getpixel(point) != rgb for point, rgb in forbid):
                if background is None or ImageChops.difference(image.crop(PAIR_AREA), background).getbbox() is None:
                    print(f'{name} passed RGB and committed count {count}', flush=True)
                    return image
        time.sleep(0.35)
    actual = [(point, image.getpixel(point), rgb) for point, rgb in (*expected, *forbid)] if image else []
    raise AssertionError(f'{name}: no settled RGB/count match. Samples {actual}')


def replay(args, output, fixture):
    if not args.image.is_file():
        raise FileNotFoundError(args.image)
    w, h = VIEWPORTS[1]
    vga = ('-vga', 'none', '-device', f'VGA,vgamem_mb=8,xres={w},yres={h}')
    guest = fr'C:\Tests\{fixture.name}'
    nova = Nova(str(args.image.resolve()), work=str(output), puts=[(str(fixture), guest)],
                vga=vga, extra_args=RTC, boot_timeout=360)
    try:
        launched = len(serial_text(output))
        log, ok = nova.run(fr'start {guest} {args.batches} {args.cycles}', 35)
        if not ok:
            raise RuntimeError(f'fixture launcher did not finish\n{log}')
        since = len(serial_text(output))
        nova.qmp.key('alt', 'f4')
        nova.move_to(0, 0)
        boot = wait_serial(output, launched, 'fixture did not start its guard in the selected ABI',
                           lambda text: 'WMSTRESS ERROR' in text or
                           (f'WMSTRESS guard ready {args.bits}-bit' in text and
                            f'[UM] Started {fixture.name} (PID ' in text), timeout=60)
        if 'WMSTRESS ERROR' in boot:
            raise AssertionError(boot[-2500:])
        require_count(output, since, 1)
        background = capture(nova, output, 'guard', 1, (GUARD,)).crop(PAIR_AREA)
        for batch in range(1, args.batches + 1):
            since = command(nova, output, 'f6', f'WMSTRESS batch {batch} held pair')
            churn = f'WMSTRESS batch {batch} churned {args.cycles} pairs'
            log = serial_text(output)
            if churn not in log[since:]:
                raise AssertionError(f'missing bounded churn completion for batch {batch}')
            ack = require_count(output, log.index(churn, since), 3)
            added = samples(batch, False)
            expanded = samples(batch, True)
            capture(nova, output, f'batch-{batch}-held', 3, added,
                    forbid=((expanded[-2][0], added[1][1]), (expanded[-1][0], added[2][1])))
            command(nova, output, 'f7', f'WMSTRESS batch {batch} resized pair')
            capture(nova, output, f'batch-{batch}-resized', 3, expanded)
            since = command(nova, output, 'f8', f'WMSTRESS batch {batch} removed pair')
            removed = require_count(output, since, 1)
            if int(removed[2]) <= int(ack[2]):
                raise AssertionError(f'batch {batch} reused a prior scene acknowledgement')
            capture(nova, output, f'batch-{batch}-clean', 1, (GUARD,), background)
        since = command(nova, output, 'f9', f'WMSTRESS finished {args.batches} batches')
        require_count(output, since, 0)
        capture(nova, output, 'finished', 0, background=background, forbid=(GUARD,))
        if args.metrics:
            metrics = [{'batch': int(batch), 'churn_ms': int(ms)}
                       for batch, ms in METRIC.findall(serial_text(output))]
            (output / 'timings.json').write_text(json.dumps(metrics, indent=2) + '\n')
    finally:
        nova.close()


def bounded(limit):
    def parse(text):
        value = int(text)
        if not 1 <= value <= limit:
            raise argparse.ArgumentTypeError(f'expected 1 through {limit}')
        return value
    return parse


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='action', required=True)
    build = commands.add_parser('build', help='build both Win32 PE fixtures without starting a guest')
    build.add_argument('output', type=Path)
    run = commands.add_parser('capture', help='capture one ABI with novarun')
    run.add_argument('image', type=Path)
    run.add_argument('output', type=Path)
    run.add_argument('--bits', type=int, required=True, choices=(32, 64))
    run.add_argument('--batches', type=bounded(8), default=4)
    run.add_argument('--cycles', type=bounded(16), default=9)
    run.add_argument('--metrics', action='store_true', help='write guest timing to a separate JSON file')
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    fixtures = build_fixtures(output)
    if args.action == 'capture':
        replay(args, output, fixtures[args.bits])


if __name__ == '__main__':
    main()
