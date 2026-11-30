#!/usr/bin/env python3
r"""Capture an owned NovaOS QEMU primary through native macOS SPICE GL.

Use the UTM-derived macOS QEMU loader and its matching render-server bundle:

    python3 tests/tools/wm_spice_primary.py build/spice-primary \
      --qemu /path/to/qemu-system-x86_64-v5 --image /path/to/nova.img \
      --firmware /opt/homebrew/share/qemu/edk2-x86_64-code.fd \
      --render-bundle /path/to/UTM.app

The runner uses a snapshot of the image, a private Unix socket and a single
active primary with the device advertising two outputs. PyPI Pillow reads the
resulting PPMs. Use --build-only to link the native probe without booting NovaOS.
"""

import argparse
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

from PIL import Image

PROFILE = 'virtio-vga-gl,id=gpu,blob=on,hostmem=1G,max_outputs=2,xres=1920,yres=1080'
WIDTH, HEIGHT = 1920, 1080
Q35_CPU = 'qemu64,+rdtscp,+ssse3,+sse4.1,+sse4.2,+popcnt,+xsave,+xsaveopt,+avx,+f16c'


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


def capture(args, client, output):
    if ',' in str(args.image) or ',' in str(args.firmware):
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
        argv = [str(args.qemu.resolve()), '-L', str(args.firmware.resolve().parent),
                '-machine', 'q35', '-accel', 'tcg', '-cpu', Q35_CPU, '-m', '2048', '-smp', '2',
                '-drive', f'if=pflash,format=raw,readonly=on,file={args.firmware.resolve()}',
                '-drive', f'format=raw,file={args.image.resolve()},snapshot=on',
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
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('the SPICE GL IOSurface capture requires macOS')
    if not args.build_only and not all(p and p.is_file() for p in (args.qemu, args.image, args.firmware)):
        parser.error('capture requires --qemu, --image and --firmware')
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    client = build_client(output, args.frameworks.resolve())
    if not args.build_only:
        capture(args, client, output)


if __name__ == '__main__':
    main()
