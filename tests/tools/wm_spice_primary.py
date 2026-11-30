#!/usr/bin/env python3
r"""Capture an owned NovaOS QEMU primary through native macOS SPICE GL.

Use the UTM-derived macOS QEMU loader and its matching render-server bundle:

    python3 tests/tools/wm_spice_primary.py build/spice-primary \
      --qemu /path/to/qemu-system-x86_64-v5 --image /path/to/nova.img \
      --firmware /opt/homebrew/share/qemu/edk2-x86_64-code.fd \
      --render-bundle /path/to/UTM.app

The runner uses a snapshot of the image, a private Unix socket and a single
active primary with the device advertising two outputs. For a GL scanout
diagnostic image, also pass --writer-pe /path/to/gltest.exe or gltest32.exe.
Add --ring3-handoff for the combined GL scene diagnostic image. It builds the
ordinary client with the matching MinGW compiler and checks Win+L on the same
SPICE connection.
Use --native-writer on a dedicated Ring 3 compositor image to start the
writer from the desktop shell without installing Mesa or opening Terminal.
The runner uses Mesa 3D installed in the image, or installs it offline from
--mesa-stage DIR prepared by tools/ci/stage-graphics.sh. Pillow reads the PPMs.
Use --build-only to link the native probe without booting NovaOS.
"""

import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import time

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from novarun import keys_for, make_data

PROFILE = 'virtio-vga-gl,id=gpu,blob=on,hostmem=1G,max_outputs=2,xres=1920,yres=1080'
WIDTH, HEIGHT = 1920, 1080
Q35_CPU = 'qemu64,+rdtscp,+ssse3,+sse4.1,+sse4.2,+popcnt,+xsave,+xsaveopt,+avx,+f16c'
GUEST_WRITER = r'C:\Tests\glwriter.exe'
GUEST_NATIVE_WRITER = r'C:\Programs\m7directprobe.exe'
GUEST_SCENE = r'C:\Tests\wmrecover.exe'
WARM_GEOMETRY = re.compile(r'present: quadrants at (-?\d+) (-?\d+) (\d+) (\d+)')
WRITER_GEOMETRY = re.compile(r'writer: magenta submitted at (-?\d+) (-?\d+) (\d+) (\d+)')
ROLE = re.compile(r'\[WM ROLE\] registered PID ([1-9]\d*) session [1-9]\d* epoch ([1-9]\d*)')
CLAIM = re.compile(r'\[WM SCENE\] Ring 3 presenter PID ([1-9]\d*) generation ([1-9]\d*) '
                   r'(\d+)x(\d+) scale (\d+)')
RELEASE = re.compile(r'\[WM SCENE\] released generation ([1-9]\d*)')
SCENE_COLOR, SCENE_BOX = (17, 201, 113), (248, 226, 264, 242)
LOCK_COLOR, LOCK_BOX = (0, 90, 158), (987, 486, 995, 494)


def build_client(output, frameworks):
    client = output / 'spice-primary'
    source = Path(__file__).with_name('fixtures') / 'spice-primary-macos.c'
    subprocess.run(['xcrun', 'clang', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(client), '-F', str(frameworks), f'-Wl,-rpath,{frameworks}',
                    '-framework', 'spice-client-glib-2.0.8', '-framework', 'glib-2.0.0',
                    '-framework', 'gobject-2.0.0', '-framework', 'CoreFoundation',
                    '-framework', 'IOSurface'], check=True)
    return client


def build_scene_client(output, writer):
    with writer.open('rb') as pe:
        dos = pe.read(64)
        if len(dos) != 64 or dos[:2] != b'MZ':
            raise ValueError(f'{writer}: missing PE header')
        pe.seek(int.from_bytes(dos[60:64], 'little'))
        if pe.read(4) != b'PE\0\0':
            raise ValueError(f'{writer}: missing PE signature')
        target = {0x14c: 'i686', 0x8664: 'x86_64'}.get(int.from_bytes(pe.read(2), 'little'))
    if not target:
        raise ValueError(f'{writer}: unsupported PE machine')
    binary = output / 'wmrecover.exe'
    source = Path(__file__).with_name('fixtures') / 'wm-recovery-client.c'
    subprocess.run([f'{target}-w64-mingw32-gcc', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(binary), '-luser32', '-lgdi32', '-lshell32'], check=True)
    return binary


def wait_file(path, needle, process, timeout):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if path.is_file() and needle in path.read_bytes():
            return
        if process.poll() is not None:
            break
        time.sleep(0.15)
    raise RuntimeError(f'{needle!r} absent from {path}')


def qmp(stream, command, **arguments):
    stream.write((json.dumps({'execute': command, 'arguments': arguments}) + '\n').encode())
    stream.flush()
    while True:
        line = stream.readline()
        if not line:
            raise EOFError(f'QMP connection closed during {command}')
        reply = json.loads(line)
        if 'error' in reply:
            raise RuntimeError(f'{command}: {reply["error"]["desc"]}')
        if 'return' in reply:
            return reply['return']


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def report_image(path):
    with Image.open(path) as picture:
        image = picture.convert('RGB')
        if image.size != (WIDTH, HEIGHT):
            raise AssertionError(f'{path}: unexpected viewport {image.size}')
        nonblack = sum(color != (0, 0, 0) for color in image.getdata())
        print(f'{path.name}: {WIDTH}x{HEIGHT}, {nonblack} nonblack pixels')
        return nonblack


def capture_lock(probe, output, stream, serial, emulator):
    log = output / 'capture.log'
    wait_file(log, b'Saved full desktop', probe, 45)
    start = serial.stat().st_size
    key(stream, 'meta_l', 'l')
    released = serial_pattern(serial, emulator, start, RELEASE)
    locked = serial_pattern(serial, emulator, start, r'\[LOGON\] Lock screen')
    if released.start() >= locked.start():
        raise AssertionError('the compositor release did not precede secure desktop presentation')
    if probe.wait(timeout=80):
        raise RuntimeError(f'SPICE lock capture failed; see {log}')
    test_scene_box(output / 'locked.ppm', LOCK_BOX, LOCK_COLOR)
    if CLAIM.search(serial.read_bytes()[start:].decode('latin1')):
        raise AssertionError('Ring 3 claimed the protected desktop')
    print('PASS Win+L released Ring 3 presentation and displayed the secure desktop')


def serial_pattern(path, emulator, offset, pattern, timeout=45):
    deadline = time.monotonic() + timeout
    while emulator.poll() is None and time.monotonic() < deadline:
        transcript = path.read_bytes()[offset:].decode('latin1')
        match = re.search(pattern, transcript)
        if match:
            return match
        time.sleep(0.15)
    raise RuntimeError(f'missing serial marker {pattern!r}; see {path}')


def key(stream, *names, hold=75):
    qmp(stream, 'send-key', keys=[{'type': 'qcode', 'data': name} for name in names],
        **{'hold-time': hold})


def type_guest(stream, command):
    for index, char in enumerate(command + '\n', start=1):
        key(stream, *keys_for(char), hold=30)
        time.sleep(0.05)
        if index % 40 == 0:
            time.sleep(1)


@contextmanager
def writer_observer(client, spice_socket, output, mode):
    log = output / 'spice-writer.log'
    with log.open('wb') as capture_log:
        proc = subprocess.Popen([str(client), str(spice_socket), str(WIDTH), str(HEIGHT),
                                 str(output), mode],
                                stdout=capture_log, stderr=subprocess.STDOUT)
        try:
            wait_file(log, b'GL primary scanout 1920x1080', proc, 20)
            yield proc, log
            if proc.wait(timeout=5):
                raise RuntimeError(f'SPICE writer capture failed; see {log}')
        finally:
            stop(proc)


def writer_frame(observer, output, phase):
    proc, log = observer
    wait_file(log, f'Saved phase {phase}'.encode(), proc, 30)
    return output / f'{phase}.ppm'


def test_color(frame, geometry, color):
    x, y, w, h = geometry
    with Image.open(frame) as image:
        if image.size != (WIDTH, HEIGHT) or not (0 <= x < x + w <= WIDTH and
                                                 0 <= y < y + h <= HEIGHT and w > 16 and h > 16):
            raise AssertionError(f'{frame}: invalid {image.size} viewport or client {geometry}')
        inside = (x + 8, y + 8, x + w - 8, y + h - 8)
        extrema = image.convert('RGB').crop(inside).getextrema()
        if extrema != tuple((v, v) for v in color):
            raise AssertionError(f'{frame}: RGB range {extrema} in {inside}, expected {color}')


def test_legacy(frame, geometry):
    x, y, w, h = geometry
    colors = ((255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255))
    with Image.open(frame) as image:
        pixels = image.convert('RGB')
        for i, expected in enumerate(colors):
            point = (x + w // 4 + (i & 1) * w // 2, y + h // 4 + (i >> 1) * h // 2)
            actual = pixels.getpixel(point)
            if max(abs(a - b) for a, b in zip(actual, expected)) > 24:
                raise AssertionError(f'{frame}: pixel {point} is {actual}, expected {expected}')


def test_scene_box(frame, box, color, absent=False):
    with Image.open(frame) as image:
        if image.size != (WIDTH, HEIGHT):
            raise AssertionError(f'{frame}: unexpected viewport {image.size}')
        crop = image.convert('RGB').crop(box)
        if absent:
            if color in crop.getdata():
                raise AssertionError(f'{frame}: ordinary client RGB persists in protected frame')
        elif crop.getextrema() != tuple((value, value) for value in color):
            raise AssertionError(f'{frame}: RGB range {crop.getextrema()} in {box}, expected {color}')


def ring3_claim(serial, emulator, start, armed_epoch, direct_upload):
    qualified = serial_pattern(serial, emulator, start,
                               r'\[WM GL SCENE\] qualified software upload ([1-9]\d*) '
                               r'epoch ([1-9]\d*) allocation ([1-9]\d*) binding ([1-9]\d*)')
    upload, epoch, _allocation, binding = map(int, qualified.groups())
    if epoch != armed_epoch or upload <= direct_upload:
        raise AssertionError('the qualifying software upload does not follow the same VirGL writer')
    verified = serial_pattern(serial, emulator, start + qualified.end(),
                               rf'\[WM GL SCENE\] first exact scene upload verified epoch {epoch} binding {binding}\b')
    verified_end = start + qualified.end() + verified.end()
    claim = serial_pattern(serial, emulator, verified_end, CLAIM)
    pid, generation, w, h, scale = map(int, claim.groups())
    if (w, h, scale) != (WIDTH, HEIGHT, 1):
        raise AssertionError(f'unexpected Ring 3 viewport {w}x{h} scale {scale}')
    prefix = serial.read_bytes()[:verified_end + claim.end()].decode('latin1')
    if len(list(CLAIM.finditer(prefix))) != 1:
        raise AssertionError('a Ring 3 presenter claimed before the qualified upload or verified scene')
    roles = list(ROLE.finditer(prefix))
    if not roles or int(roles[-1][1]) != pid:
        raise AssertionError(f'Ring 3 PID {pid} has no matching current role registration')
    return binding, pid, generation, int(roles[-1][2]), verified_end + claim.end()


def replay_ring3(observer, output, serial, emulator, stream, claim):
    binding, pid, generation, role_epoch, claim_end = claim
    start = serial.stat().st_size
    type_guest(stream, f'start {GUEST_SCENE}')
    serial_pattern(serial, emulator, start, r'wmrecover: painted')
    composition = serial_pattern(serial, emulator, start,
                                 rf'nova-wm\.exe \(PID {pid}, detached\): nova-wm: composed '
                                 r'1 Win32 windows, full, scene ([1-9]\d*)')
    test_scene_box(writer_frame(observer, output, 'ring3'), SCENE_BOX, SCENE_COLOR)

    start = serial.stat().st_size
    between = serial.read_bytes()[claim_end:start].decode('latin1')
    if RELEASE.search(between) or CLAIM.search(between):
        raise AssertionError('Ring 3 changed owners before the ordinary window RGB check')
    key(stream, 'meta_l', 'l')
    revoked = serial_pattern(serial, emulator, start, rf'\[WM GL SCENE\] revoked binding {binding}\b')
    released = serial_pattern(serial, emulator, start, rf'\[WM SCENE\] released generation {generation}\b')
    logon = serial_pattern(serial, emulator, start, r'\[LOGON\] Lock screen')
    if not revoked.start() < released.start() < logon.start():
        raise AssertionError('the protected desktop appeared before the qualified handoff was revoked')
    role_released = serial_pattern(serial, emulator, start, rf'\[WM ROLE\] released PID {pid} epoch ([1-9]\d*)')
    if int(role_released[1]) < role_epoch:
        raise AssertionError('the role release belongs to an older epoch')
    frame = writer_frame(observer, output, 'locked')
    test_scene_box(frame, LOCK_BOX, LOCK_COLOR)
    test_scene_box(frame, SCENE_BOX, SCENE_COLOR, absent=True)
    if CLAIM.search(serial.read_bytes()[start:].decode('latin1')):
        raise AssertionError('Ring 3 presented on the protected desktop')
    print(f'Ring 3 PID {pid}, generation {generation}, scene {composition[1]} exact RGB and Win+L verified')


def replay_writer(args, client, spice_socket, output, serial, emulator, stream):
    start = serial.stat().st_size
    key(stream, 'meta_l')
    time.sleep(1)
    type_guest(stream, 'terminal')
    time.sleep(3)
    type_guest(stream, 'serial on')
    serial_pattern(serial, emulator, start, r'\[TERM-DONE\]')
    if args.mesa_stage:
        # The stock Venus bundle also contains the separate VirGL WGL
        # libraries. The Mesa 3D bundle only installs the software ICD.
        for package in ('Mesa 3D', 'Venus'):
            start = serial.stat().st_size
            type_guest(stream, f'store install {package}')
            result = serial_pattern(serial, emulator, start,
                                    rf'\[STORE\] {re.escape(package)}: ([^\r\n]+)', 1200)
            if not result[1].startswith('Installed'):
                raise RuntimeError(result[0])
            serial_pattern(serial, emulator, start, r'\[TERM-DONE\]')

    # Keep the same connection throughout. SPICE may send copies of the
    # same Unix descriptor, whose IOSurface identifier is read only once.
    capture_mode = '--writer-scene-sequence' if args.ring3_handoff else '--writer-sequence'
    with writer_observer(client, spice_socket, output, capture_mode) as observer:
        start = serial.stat().st_size
        type_guest(stream, f'{GUEST_WRITER} present')
        geometry = serial_pattern(serial, emulator, start, WARM_GEOMETRY)
        test_legacy(writer_frame(observer, output, 'legacy'), tuple(map(int, geometry.groups())))
        serial_pattern(serial, emulator, start, r'gltest present: \d+ passed, 0 failed')
        serial_pattern(serial, emulator, start, r'\[TERM-DONE\]')
        legacy = serial_pattern(serial, emulator, start,
                                r'\[WM GL DIAG\] legacy direct submitted epoch ([1-9]\d*) frontier ([1-9]\d*)')
        armed = serial_pattern(serial, emulator, start,
                               rf'\[WM GL DIAG\] armed VirGL2 epoch {legacy[1]} retired frontier ([1-9]\d*)')
        if int(armed[1]) < int(legacy[2]):
            raise AssertionError('the arm retired an earlier frontier than the legacy draw')
        serial_pattern(serial, emulator, start, r'\[WM GL DIAG\] software ready serial \d+')

        start = serial.stat().st_size
        mode = 'writer kernel-repaint' if args.kernel_repaint else 'writer'
        # A foreground child's serial report also repaints Terminal and
        # would legitimately request the CPU writer before direct delivery.
        type_guest(stream, f'start {GUEST_WRITER} {mode}')
        coords = serial_pattern(serial, emulator, start, WRITER_GEOMETRY)
        sealed = serial_pattern(serial, emulator, start,
                                r'\[WM GL DIAG\] direct sealed serial (\d+) owner (\d+) '
                                r'(\d+)x(\d+) at (-?\d+),(-?\d+)')
        delivered = serial_pattern(serial, emulator, start,
                                   rf'\[WM GL DIAG\] direct delivered serial {sealed[1]} upload ([1-9]\d*)')
        geometry = tuple(map(int, coords.groups()))
        if geometry != tuple(map(int, (sealed[5], sealed[6], sealed[3], sealed[4]))):
            raise AssertionError('the acknowledged VirtIO writer and guest reported different geometry')
        test_color(writer_frame(observer, output, 'direct'), geometry, (255, 0, 255))

        start = serial.stat().st_size
        key(stream, 'f8')
        expected = ('writer: stopped direct; waiting for kernel repaint' if args.kernel_repaint
                    else 'writer: requested full cyan software repaint')
        serial_pattern(serial, emulator, start, re.escape(expected))
        serial_pattern(serial, emulator, start,
                       rf'\[WM GL DIAG\] drained; fresh bitmap ticket [1-9]\d* owner {sealed[2]}\b')
        test_color(writer_frame(observer, output, 'software'), geometry, (0, 255, 255))
        if args.ring3_handoff:
            claim = ring3_claim(serial, emulator, start, int(legacy[1]), int(delivered[1]))
        else:
            serial_pattern(serial, emulator, start, r'\[WM GL DIAG\] full software delivered serial [1-9]\d*; disarmed')
        key(stream, 'f9')
        serial_pattern(serial, emulator, start, r'glwriter\.exe \(PID \d+\) exited with code 0\b')
        if args.ring3_handoff:
            replay_ring3(observer, output, serial, emulator, stream, claim)
    print(f'VirGL writer handoff passed with exact magenta and cyan in client {geometry}')


def replay_native_writer(client, spice_socket, output, serial, emulator, stream):
    initial = serial_pattern(serial, emulator, 0, CLAIM)
    pid, generation, width, height, scale = map(int, initial.groups())
    if (width, height, scale) != (WIDTH, HEIGHT, 1):
        raise AssertionError('unexpected native compositor viewport')
    composed = (rf'nova-wm\.exe \(PID {pid}, detached\): nova-wm: composed '
                r'(?:[3-9]|[1-9]\d+) USER surfaces in Ring 3')
    serial_pattern(serial, emulator, 0, composed)
    with writer_observer(client, spice_socket, output, '--writer-native-sequence') as observer:
        start = serial.stat().st_size
        key(stream, 'meta_l')
        time.sleep(1)
        type_guest(stream, 'm7directprobe')
        geometry = tuple(map(int, serial_pattern(serial, emulator, start, WRITER_GEOMETRY).groups()))
        serial_pattern(serial, emulator, start, rf'\[WM SCENE\] released generation {generation}\b')
        serial_pattern(serial, emulator, start, r'\[WM GL DIAG\] direct delivered serial [1-9]\d*')
        test_color(writer_frame(observer, output, 'direct'), geometry, (255, 0, 255))

        start = serial.stat().st_size
        key(stream, 'f8')
        serial_pattern(serial, emulator, start, r'\[WM GL DIAG\] drained; fresh bitmap ticket [1-9]\d*')
        test_color(writer_frame(observer, output, 'software'), geometry, (0, 255, 255))
        resumed = serial_pattern(serial, emulator, start, CLAIM)
        if int(resumed[1]) != pid or int(resumed[2]) <= generation:
            raise AssertionError('the native compositor did not reclaim the scanout in a new generation')
        serial_pattern(serial, emulator, start + resumed.end(), composed)
    print(f'PASS native VirGL direct and software handoff, compositor PID {pid}, generation {resumed[2]}')


def capture(args, client, output):
    if any(',' in str(p) for p in (args.image, args.firmware, output)):
        raise ValueError('image and firmware paths must fit a QEMU drive argument')
    env = os.environ.copy()
    if args.render_bundle:
        bundle = args.render_bundle.resolve() / 'Contents'
        env['RENDER_SERVER_EXEC_PATH'] = str(bundle / 'XPCServices/QEMUHelper.xpc/Contents/MacOS/'
                                               'QEMURenderServer.app/Contents/MacOS/QEMURenderServer')
        env['VK_DRIVER_FILES'] = str(bundle / 'Resources/vulkan/icd.d/kosmickrisp_mesa_icd.json')
    with tempfile.TemporaryDirectory(prefix='nova-spice-', dir='/tmp') as directory:
        socket_dir = Path(directory)
        serial = output / 'serial.log'
        spice_socket, qmp_socket = socket_dir / 'spice.sock', socket_dir / 'qmp.sock'
        extra_drives = []
        if args.writer_pe:
            data = output / 'writer-data.img'
            puts = [(str(args.writer_pe.resolve()), GUEST_WRITER)]
            if args.ring3_handoff:
                puts.append((str(build_scene_client(output, args.writer_pe)), GUEST_SCENE))
            if args.native_writer:
                binary = output / 'm7directprobe.exe'
                source = Path(__file__).with_name('fixtures') / 'wm-native-gpu-writer.c'
                subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-O2', '-Wall',
                                '-Wextra', '-Werror', '-mwindows', str(source), '-o', str(binary)],
                               check=True)
                puts.append((str(binary), GUEST_NATIVE_WRITER))
            if args.mesa_stage:
                puts += [(str(args.mesa_stage / '7zip'), r'C:\Programs\7-Zip'),
                         (str(args.mesa_stage / 'downloads'), r'C:\Downloads')]
            make_data(str(data), puts, 1024 if args.mesa_stage else 64)
            extra_drives = ['-drive', f'format=raw,file={data}']
        argv = [str(args.qemu.resolve()), '-L', str(args.firmware.resolve().parent),
                '-machine', 'q35', '-accel', 'tcg', '-cpu', Q35_CPU, '-m', '2048', '-smp', '2',
                '-drive', f'if=pflash,format=raw,readonly=on,file={args.firmware.resolve()}',
                '-drive', f'format=raw,file={args.image.resolve()},snapshot=on', *extra_drives,
                '-vga', 'none', '-device', PROFILE, '-nic', 'none', '-display', 'none',
                '-spice', f'unix=on,addr={spice_socket},disable-ticketing=on,gl=on',
                '-qmp', f'unix:{qmp_socket},server=on,wait=off', '-serial', f'file:{serial}',
                '-rtc', 'base=2026-11-30T10:00:00,clock=vm']
        (output / 'qemu-argv.json').write_text(json.dumps(argv, indent=2) + '\n')
        with (output / 'qemu.log').open('wb') as qemu_log:
            emulator = subprocess.Popen(argv, env=env, stdout=qemu_log, stderr=subprocess.STDOUT)
            try:
                wait_file(serial, b'has 2 outputs: the primary monitor is its output 1', emulator, 180)
                wait_file(serial, b'Desktop event loop started', emulator, 180)
                if args.software_first_smoke or args.native_writer:
                    wait_file(serial, b'software-first armed VirGL2', emulator, 90)
                    wait_file(serial, b'[WM GL SCENE] first exact scene upload verified', emulator, 90)
                    wait_file(serial, b'[WM SCENE] Ring 3 presenter PID', emulator, 90)
                if args.writer_pe:
                    with socket.socket(socket.AF_UNIX) as monitor:
                        monitor.settimeout(8)
                        monitor.connect(str(qmp_socket))
                        with monitor.makefile('rwb') as stream:
                            stream.readline()
                            qmp(stream, 'qmp_capabilities')
                            if args.native_writer:
                                replay_native_writer(client, spice_socket, output, serial, emulator, stream)
                            else:
                                replay_writer(args, client, spice_socket, output, serial, emulator, stream)
                            qmp(stream, 'quit')
                    return
                with (output / 'capture.log').open('wb') as capture_log:
                    desktop = ['--desktop'] if args.software_first_smoke else []
                    target = output / 'primary-gl.ppm'
                    if args.lock_smoke:
                        desktop = ['--desktop-lock']
                        target = output
                    probe = subprocess.Popen([str(client), str(spice_socket), str(WIDTH), str(HEIGHT),
                                              str(target), *desktop],
                                             stdout=capture_log, stderr=subprocess.STDOUT)
                    try:
                        wait_file(output / 'capture.log', b'GL primary scanout 1920x1080', probe, 30)
                        with socket.socket(socket.AF_UNIX) as monitor:
                            monitor.settimeout(8)
                            monitor.connect(str(qmp_socket))
                            with monitor.makefile('rwb') as stream:
                                stream.readline()
                                qmp(stream, 'qmp_capabilities')
                                qmp(stream, 'screendump', device='gpu', head=0,
                                    filename=str(output / 'qmp-primary.ppm'))
                                # Produce a desktop damage event while the local GL client is attached.
                                qmp(stream, 'human-monitor-command', **{'command-line': 'mouse_move 173 160'})
                                if probe.poll() is None:
                                    qmp(stream, 'send-key', keys=[{'type': 'qcode', 'data': 'meta_l'}],
                                        **{'hold-time': 80})
                                if args.lock_smoke:
                                    capture_lock(probe, output, stream, serial, emulator)
                                elif probe.wait(timeout=50):
                                    raise RuntimeError('primary GL capture failed; see capture.log')
                                qmp(stream, 'quit')
                    finally:
                        stop(probe)
            finally:
                stop(emulator)
    if not report_image(output / 'primary-gl.ppm'):
        raise AssertionError('SPICE produced only black pixels')
    report_image(output / 'qmp-primary.ppm')
    if args.software_first_smoke:
        print('PASS VirGL software-first boot, Ring 3 claim and visible desktop')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path, help='new artifact directory')
    parser.add_argument('--frameworks', type=Path, default=Path('/Applications/UTM.app/Contents/Frameworks'))
    parser.add_argument('--build-only', action='store_true')
    parser.add_argument('--qemu', type=Path)
    parser.add_argument('--image', type=Path)
    parser.add_argument('--firmware', type=Path)
    parser.add_argument('--render-bundle', type=Path, help='UTM.app containing the QEMU render-server helper')
    parser.add_argument('--writer-pe', type=Path, help='gltest.exe or gltest32.exe built with the writer subcommand')
    parser.add_argument('--kernel-repaint', action='store_true',
                        help='require the kernel to trigger the writer fixture repaint')
    parser.add_argument('--ring3-handoff', action='store_true',
                        help='extend the writer replay with the qualified Ring 3 scene and Win+L')
    parser.add_argument('--native-writer', action='store_true',
                        help='test direct presentation and return to the dedicated compositor')
    parser.add_argument('--software-first-smoke', action='store_true',
                        help='capture a Ring 3 desktop booted from software on a VirGL primary')
    parser.add_argument('--lock-smoke', action='store_true',
                        help='also verify the transition to the secure desktop')
    parser.add_argument('--mesa-stage', type=Path, help='optional offline Mesa files for the diagnostic guest')
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('the SPICE GL IOSurface capture requires macOS')
    if not args.build_only and not all(p and p.is_file() for p in (args.qemu, args.image, args.firmware)):
        parser.error('capture requires --qemu, --image and --firmware')
    if args.writer_pe and not args.writer_pe.is_file():
        parser.error('--writer-pe must be a gltest PE executable')
    if args.software_first_smoke and args.writer_pe:
        parser.error('--software-first-smoke does not use a writer fixture')
    if args.lock_smoke and not args.software_first_smoke:
        parser.error('--lock-smoke requires --software-first-smoke')
    if (args.kernel_repaint or args.ring3_handoff) and not args.writer_pe:
        parser.error('--kernel-repaint and --ring3-handoff require --writer-pe')
    if args.native_writer and (not args.writer_pe or args.ring3_handoff or
                               args.kernel_repaint or args.mesa_stage):
        parser.error('--native-writer requires --writer-pe on the dedicated compositor image')
    if args.mesa_stage and (not args.writer_pe or not all(
            (args.mesa_stage / d).is_dir() for d in ('7zip', 'downloads'))):
        parser.error('--mesa-stage requires --writer-pe and a graphics stage with 7zip/ and downloads/')
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    client = build_client(output, args.frameworks.resolve())
    if not args.build_only:
        capture(args, client, output)


if __name__ == '__main__':
    main()
