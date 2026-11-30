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
WARM_GEOMETRY = re.compile(r'present: quadrants at (-?\d+) (-?\d+) (\d+) (\d+)')
WRITER_GEOMETRY = re.compile(r'writer: magenta submitted at (-?\d+) (-?\d+) (\d+) (\d+)')


def build_client(output, frameworks):
    client = output / 'spice-primary'
    source = Path(__file__).with_name('fixtures') / 'spice-primary-macos.c'
    subprocess.run(['xcrun', 'clang', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(client), '-F', str(frameworks), f'-Wl,-rpath,{frameworks}',
                    '-framework', 'spice-client-glib-2.0.8', '-framework', 'glib-2.0.0',
                    '-framework', 'gobject-2.0.0', '-framework', 'CoreFoundation',
                    '-framework', 'IOSurface'], check=True)
    return client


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
def writer_observer(client, spice_socket, output):
    log = output / 'spice-writer.log'
    with log.open('wb') as capture_log:
        proc = subprocess.Popen([str(client), str(spice_socket), str(WIDTH), str(HEIGHT),
                                 str(output), '--writer-sequence'],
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
    with writer_observer(client, spice_socket, output) as observer:
        start = serial.stat().st_size
        type_guest(stream, f'{GUEST_WRITER} present')
        geometry = serial_pattern(serial, emulator, start, WARM_GEOMETRY)
        test_legacy(writer_frame(observer, output, 'legacy'), tuple(map(int, geometry.groups())))
        serial_pattern(serial, emulator, start, r'gltest present: \d+ passed, 0 failed')
        serial_pattern(serial, emulator, start, r'\[TERM-DONE\]')
        serial_pattern(serial, emulator, start, r'\[WM GL DIAG\] legacy direct submitted epoch \d+ frontier [1-9]\d*')
        serial_pattern(serial, emulator, start, r'\[WM GL DIAG\] armed VirGL2 epoch \d+ retired frontier [1-9]\d*')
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
        serial_pattern(serial, emulator, start,
                       rf'\[WM GL DIAG\] direct delivered serial {sealed[1]} upload [1-9]\d*')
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
        serial_pattern(serial, emulator, start, r'\[WM GL DIAG\] full software delivered serial [1-9]\d*; disarmed')
        test_color(writer_frame(observer, output, 'software'), geometry, (0, 255, 255))
    key(stream, 'f9')
    serial_pattern(serial, emulator, start, r'glwriter\.exe \(PID \d+\) exited with code 0\b')
    print(f'VirGL writer handoff passed with exact magenta and cyan in client {geometry}')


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
                if args.writer_pe:
                    with socket.socket(socket.AF_UNIX) as monitor:
                        monitor.settimeout(8)
                        monitor.connect(str(qmp_socket))
                        with monitor.makefile('rwb') as stream:
                            stream.readline()
                            qmp(stream, 'qmp_capabilities')
                            replay_writer(args, client, spice_socket, output, serial, emulator, stream)
                            qmp(stream, 'quit')
                    return
                with (output / 'capture.log').open('wb') as capture_log:
                    probe = subprocess.Popen([str(client), str(spice_socket), str(WIDTH), str(HEIGHT),
                                              str(output / 'primary-gl.ppm')],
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
                                if probe.wait(timeout=50):
                                    raise RuntimeError('primary GL capture failed; see capture.log')
                                qmp(stream, 'quit')
                    finally:
                        stop(probe)
            finally:
                stop(emulator)
    if not report_image(output / 'primary-gl.ppm'):
        raise AssertionError('SPICE produced only black pixels')
    report_image(output / 'qmp-primary.ppm')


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
    parser.add_argument('--mesa-stage', type=Path, help='optional offline Mesa files for the diagnostic guest')
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('the SPICE GL IOSurface capture requires macOS')
    if not args.build_only and not all(p and p.is_file() for p in (args.qemu, args.image, args.firmware)):
        parser.error('capture requires --qemu, --image and --firmware')
    if args.writer_pe and not args.writer_pe.is_file():
        parser.error('--writer-pe must be a gltest PE executable')
    if args.kernel_repaint and not args.writer_pe:
        parser.error('--kernel-repaint requires --writer-pe')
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
