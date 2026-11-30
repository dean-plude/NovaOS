#!/usr/bin/env python3
"""Optional Ring 3 scene recovery replay in a local NovaOS QEMU guest.

    python3 tests/tools/wm_recovery.py RING3.img build/wm-recovery

Use a NovaOS image built with NOVA_WM_SCENE_TEST=ON.
Capture needs Pillow, x86_64 MinGW GCC and the QEMU/OVMF and FAT tools used
by tools/novarun.py. Set NOVARUN_OVMF when the firmware is outside its default
search paths. The replay uses a disposable data disk and keeps screenshots
and the raw serial log in the requested output directory.
"""

import argparse
from pathlib import Path
import re
import subprocess
import sys
import time

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
from novarun import Nova

CLAIM = r'\[WM SCENE\] Ring 3 presenter PID (\d+) generation (\d+) (\d+)x(\d+) scale (\d+)'
RELEASE = r'\[WM SCENE\] released generation (\d+)'
SCENE_EVENT = re.compile(f'{CLAIM}|{RELEASE}')
REGISTER = r'\[WM ROLE\] registered PID (\d+) session (\d+) epoch (\d+)'
TERMINAL = r'nova-wm: painted Terminal in Ring 3, 1 windows, \d+ viewport bytes, scene \d+'
COMPOSE = r'nova-wm: composed 1 Win32 windows, (?:full|partial), scene \d+'
CLIENT_RGB = (17, 201, 113)
CLIENT_BOX = (248, 226, 264, 242)
BOOT_MODE = (1920, 1080)
NEW_MODE = (1024, 768)


def replay(nova, dest, terminal_in_ring3, suspend_only=False, virtio_2d=False):
    serial = dest / 'serial.log'

    def log():
        return serial.read_text(encoding='latin1')

    def wait(pattern, start=0, timeout=55):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            current = log()
            found = re.search(pattern, current[start:])
            if found:
                return found, start + found.end()
            time.sleep(0.25)
        raise AssertionError(f'missing {pattern} after offset {start}\n{log()[-3000:]}')

    def run(command, expected=''):
        output, done = nova.run(command, 35)
        if not done or expected not in output:
            raise AssertionError(f'{command} failed\n{output}')

    def rgb_box(image, box, color):
        return image.crop(box).getextrema() == tuple((value, value) for value in color)

    def screenshot(name, mode, pixels, timeout=25):
        deadline = time.monotonic() + timeout
        path = dest / f'{name}.png'
        while time.monotonic() < deadline:
            nova.shot(str(path))
            with Image.open(path) as raw:
                screen = raw.convert('RGB')
            if screen.size == mode and all(rgb_box(screen, box, color) for box, color in pixels):
                return
            time.sleep(0.45)
        got = [(box, screen.crop(box).getextrema()) for box, _ in pixels]
        raise AssertionError(f'{name}: size {screen.size}, samples {got}')

    def pending_scene(start, mode, name, pid=None, previous_generation=0, *, already_active=False):
        deadline = time.monotonic() + 60
        event_start = 0 if already_active else start
        while time.monotonic() < deadline:
            current = log()
            events = list(SCENE_EVENT.finditer(current, event_start))
            if events and events[-1][1] is not None:
                claim = events[-1]
                owner, generation, w, h, scale = map(int, claim.groups()[:5])
                composition = re.search(COMPOSE, current[max(start, claim.end()):])
                if composition and (w, h, scale) == (*mode, 1) and generation > previous_generation:
                    assert pid is None or pid == owner, claim.group()
                    screenshot(name, mode, [(CLIENT_BOX, CLIENT_RGB)])
                    latest = list(SCENE_EVENT.finditer(log(), event_start))[-1]
                    if latest.group() == claim.group():
                        print(f'PASS {name}: {claim.group()}, {composition.group()}, exact client RGB', flush=True)
                        return owner, generation
            time.sleep(0.25)
        raise AssertionError(f'{name}: no active, committed scene after offset {start}\n{log()[-3000:]}')

    def scene_released(start, generation):
        wait(RELEASE, start)
        events = list(SCENE_EVENT.finditer(log(), start))
        assert events and events[-1][6] is not None and int(events[-1][6]) >= generation, events[-1].group()

    def open_terminal(mode, generation, name):
        start = len(log())
        nova.qmp.key('meta_l')
        time.sleep(1)
        nova.qmp.type('terminal\n')
        wait(TERMINAL if terminal_in_ring3 else RELEASE, start)
        time.sleep(2)
        run('serial on', 'Terminal output is copied')
        run('echo recovery terminal', 'recovery terminal')
        x = mode[0] // 2 + 36
        screenshot(name, mode, [((x, 180, x + 8, 188), (12, 12, 12))])
        if terminal_in_ring3:
            assert not re.search(RELEASE, log()[start:]), 'presenter released while Terminal was composed'
            print(f'PASS {name}: Terminal ACK, continuous presenter and exact Terminal background', flush=True)
        else:
            scene_released(start, generation)
            print(f'PASS {name}: released scene at or after generation {generation}, exact Terminal background', flush=True)

    registered, _ = wait(REGISTER)
    pid, session, epoch = map(int, registered.groups())
    mark = len(log())
    run(r'start C:\Tests\wmrecover.exe')
    nova.qmp.key('alt', 'f4')
    nova.move_to(0, 0)
    wait('wmrecover: painted', mark)
    _, generation = pending_scene(mark, BOOT_MODE, 'initial-scene', pid, already_active=terminal_in_ring3)

    if suspend_only:
        open_terminal(BOOT_MODE, generation, 'terminal-before-suspend')
        upload = r'\[WM VIRTIO\] full transfer and flush verified epoch (\d+) allocation \d+ binding (\d+)'
        previous_upload = list(re.finditer(upload, log()))[-1] if virtio_2d else None
        mark = len(log())
        nova.qmp.type('sleeptest\n')
        _, sleep = wait(r'\[SHELL\] Sleeping', mark)
        release = re.search(RELEASE, log()[mark:sleep])
        assert release and int(release[1]) >= generation, 'scene was not revoked before sleep'
        assert not re.search(CLAIM, log()[mark:]), 'peer claimed during entry to sleep'
        deadline = time.monotonic() + 60
        while nova.status() != 'suspended':
            if time.monotonic() >= deadline:
                raise AssertionError('QEMU did not enter suspended state')
            time.sleep(.25)
        response = nova.qmp.cmd('system_wakeup')
        assert 'return' in response, response
        _, awake = wait(r'\[SLEEP\] Woke up', sleep, 90)
        assert not re.search(CLAIM, log()[sleep:awake]), 'peer claimed while suspended'
        wait(rf'\[WM ROLE\] released PID {pid} epoch {epoch}\b', mark)
        successor, after = wait(REGISTER, awake)
        replacement, new_session, new_epoch = map(int, successor.groups())
        assert replacement != pid and new_session == session and new_epoch > epoch, successor.group()
        wait(rf'\[WM ROLE\] control acknowledged epoch {new_epoch} sequence 1\b', after)
        wait(r'\[UM\] sleeptest\.exe \(PID \d+\) exited', awake)
        mark = len(log())
        nova.qmp.key('alt', 'f4')
        pending_scene(mark, BOOT_MODE, 'after-suspend', replacement, generation, already_active=True)
        if previous_upload:
            resumed_upload, _ = wait(upload, awake)
            assert int(resumed_upload[1]) > int(previous_upload[1]), resumed_upload.group()
            assert int(resumed_upload[2]) != int(previous_upload[2]), resumed_upload.group()
            print(f'PASS new VirtIO output epoch and binding: {resumed_upload.group()}', flush=True)
        print(f'PASS ACPI S3 on the same session, renewed role epoch {epoch} -> {new_epoch}', flush=True)
        return

    open_terminal(BOOT_MODE, generation, 'native-terminal')
    mark = len(log())
    nova.qmp.key('alt', 'f4')
    if terminal_in_ring3:
        screenshot('after-terminal', BOOT_MODE, [(CLIENT_BOX, CLIENT_RGB)])
        assert not re.search(RELEASE, log()[mark:]), 'presenter released when Terminal closed'
    else:
        _, generation = pending_scene(mark, BOOT_MODE, 'after-terminal', pid, generation)

    mark = len(log())
    nova.qmp.key('f10')
    wait('wmrecover: modeset requested', mark)
    wait('wmrecover: modeset result 0', mark)
    release, _ = wait(RELEASE, mark)
    assert int(release[1]) >= generation, release.group()
    wait(r'\[GDI\] 1024x768 device, scale 1x', mark)
    _, generation = pending_scene(mark, NEW_MODE, 'after-modeset', pid, generation)

    open_terminal(NEW_MODE, generation, 'terminal-after-modeset')
    mark = len(log())
    run(f'taskkill /pid {pid}', 'Sent termination signal')
    _, after = wait(rf'\[WM ROLE\] released PID {pid} epoch {epoch}\b', mark)
    successor, _ = wait(REGISTER, after)
    replacement, new_session, new_epoch = map(int, successor.groups())
    assert replacement != pid and new_session == session and new_epoch > epoch, successor.group()
    wait(rf'\[WM ROLE\] control acknowledged epoch {new_epoch} sequence 1\b', after)
    mark = len(log())
    nova.qmp.key('alt', 'f4')
    scene_start = after if terminal_in_ring3 else mark
    _, generation = pending_scene(scene_start, NEW_MODE, 'after-peer-restart', replacement, generation)
    print(f'PASS taskkill epoch {epoch} -> {new_epoch}', flush=True)

    mark = len(log())
    nova.qmp.key('f9')
    wait(r'\[UAC\] Consent prompt for [^\n]*wmrecover\.exe', mark)
    scene_released(mark, generation)
    wait(rf'\[WM ROLE\] parked PID {replacement} epoch {new_epoch} for consent', mark)
    screenshot('uac-protected', NEW_MODE, [((722, 273, 730, 281), (43, 43, 43))])
    assert not re.search(CLAIM, log()[mark:]), 'Ring 3 claimed while UAC was active'
    assert not re.search(rf'\[WM ROLE\] released PID {replacement}\b', log()[mark:])
    with Image.open(dest / 'uac-protected.png') as shot:
        assert not rgb_box(shot.convert('RGB'), CLIENT_BOX, CLIENT_RGB)
    print('PASS UAC: revoked scene, parked role, exact protected dialog surface', flush=True)

    mark = len(log())
    nova.qmp.key('alt', 'n')
    wait(r'\[UAC\] [^\n]*wmrecover[^\n]*: refused', mark)
    rejoined, after = wait(rf'\[WM ROLE\] rejoined PID {replacement} session {session} epoch (\d+) after consent', mark)
    resumed_epoch = int(rejoined[1])
    assert resumed_epoch > new_epoch, rejoined.group()
    wait(rf'\[WM ROLE\] control acknowledged epoch {resumed_epoch} sequence 1\b', after)
    owner, generation = pending_scene(mark, NEW_MODE, 'after-uac', replacement, generation)

    mark = len(log())
    nova.qmp.key('meta_l', 'l')
    wait(r'\[LOGON\] Lock screen', mark)
    scene_released(mark, generation)
    wait(rf'\[WM ROLE\] revoking PID {owner} \(session unavailable\)', mark)
    wait(rf'\[WM ROLE\] released PID {owner} epoch \d+', mark)
    screenshot('locked-protected', NEW_MODE, [((539, 330, 547, 338), (0, 90, 158))])
    time.sleep(2)
    assert not re.search(CLAIM, log()[mark:]), 'Ring 3 claimed the protected lock screen'
    with Image.open(dest / 'locked-protected.png') as shot:
        assert not rgb_box(shot.convert('RGB'), CLIENT_BOX, CLIENT_RGB)
    print('PASS Win+L: released scene and role, exact protected lock avatar', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('image', type=Path, help='NovaOS image with Ring 3 scenes enabled')
    parser.add_argument('output', type=Path, help='directory for the serial log and QMP captures')
    parser.add_argument('--virtio-2d', action='store_true', help='use an owned primary VirtIO 2D scanout')
    parser.add_argument('--terminal-in-ring3', action='store_true',
                        help='check the Terminal snapshot path on M4 and later images')
    parser.add_argument('--suspend-only', action='store_true', help='check the ACPI S3 handoff and wake')
    args = parser.parse_args()
    if args.suspend_only and not args.terminal_in_ring3:
        parser.error('--suspend-only requires --terminal-in-ring3')
    if not args.image.is_file():
        parser.error(f'image does not exist: {args.image}')
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)

    source = Path(__file__).with_name('fixtures') / 'wm-recovery-client.c'
    client = output / 'wmrecover.exe'
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(client), '-luser32', '-lgdi32', '-lshell32'], check=True)
    device = 'virtio-vga,id=gpu,max_outputs=2' if args.virtio_2d else 'VGA,vgamem_mb=8'
    nova = Nova(str(args.image.resolve()), work=str(output),
                puts=[(str(client), r'C:\Tests\wmrecover.exe')],
                vga=('-vga', 'none', '-device', f'{device},xres=1920,yres=1080'),
                extra_args=('-rtc', 'base=2026-11-30T10:00:00,clock=vm'), boot_timeout=360, net=False)
    nova.uac_auto = False
    try:
        replay(nova, output, args.terminal_in_ring3, args.suspend_only, args.virtio_2d)
    except Exception:
        try:
            nova.shot(str(output / 'failure.png'))
        except Exception as error:
            print(f'could not capture failure screenshot: {error}', file=sys.stderr)
        raise
    finally:
        nova.close()


if __name__ == '__main__':
    main()
