#!/usr/bin/env python3
"""Replay the M7 process lifetime checks on a modular NovaOS image."""
import argparse
import re
from pathlib import Path
import subprocess
import time

from PIL import Image

from wm_scene import Nova, RTC, wait_serial


def visible_pixel(guest, screenshot, color, timeout=12):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        guest.shot(str(screenshot))
        with Image.open(screenshot) as image:
            rgb = image.convert('RGB')
            for y in range(0, rgb.height, 3):
                for x in range(0, rgb.width, 3):
                    if rgb.getpixel((x, y)) == color:
                        return x, y
        time.sleep(.25)
    raise AssertionError(f'color {color} was not presented in {screenshot}')


def open_alternate_launcher(guest, output):
    visible_pixel(guest, output / 'alternate-desktop.png', (18, 62, 74))
    guest.click(85, 73)


def exercise_client(guest, output):
    x, y = visible_pixel(guest, output / 'alternate-client.png', (0, 120, 212))
    guest.click(x + 24, y + 125)
    visible_pixel(guest, output / 'alternate-input.png', (255, 192, 48))
    guest.click(105, 29)
    guest.qmp.key('alt', 'f4')


def capture_restored_surfaces(guest, output):
    serial = output / 'serial.log'
    match = re.search(r'wm-isolation: PASS compositor \d+ restarted as (\d+)',
                      serial.read_text(encoding='latin1'))
    if not match:
        raise AssertionError('replacement compositor PID was not recorded')
    pid = match[1]
    frame = re.compile(
        rf'Ring 3 presenter PID {pid}\b[\s\S]*'
        rf'PID {pid}[^\n]*composed (?:[3-9]|[1-9]\d+) (?:Win32 windows|USER surfaces)'
    )
    wait_serial(output, 0, 'replacement compositor never published the surviving windows',
                frame.search, 15)
    guest.shot(str(output / 'restored-surfaces.png'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--switch-shell', action='store_true',
                        help='exercise the alternate launcher and restore Explorer')
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    fixture = Path(__file__).with_name('fixtures') / 'wm-process-isolation.c'
    executable = output / 'wmisolate.exe'
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-O2', str(fixture), '-o', str(executable), '-luser32', '-ladvapi32'], check=True)
    vga = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
    guest = Nova(str(args.image.resolve()), work=str(output), vga=vga,
                 extra_args=RTC, boot_timeout=360,
                 puts=[(str(executable), r'C:\Tests\wmisolate.exe')])
    try:
        command = r'C:\Tests\wmisolate.exe'
        actions = ((r'PASS compositor \d+ restarted as \d+',
                    lambda vm: capture_restored_surfaces(vm, output)),)
        expected = 'wm-isolation: PASS process lifetime'
        if args.switch_shell:
            command += ' --switch-shell'
            expected = 'wm-isolation: PASS shell replacement'
            actions = (
                ('hide the transitional Terminal window', lambda vm: vm.qmp.key('meta_l', 'd')),
                ('alternate launcher ready', lambda vm: open_alternate_launcher(vm, output)),
                ('alternate client ready', lambda vm: exercise_client(vm, output)),
            )
        log, completed = guest.run(command, 240, acts=actions)
        print(log)
        if not completed or expected not in log:
            guest.shot(str(output / 'failure.png'))
            raise AssertionError('M7 process isolation replay did not complete')
        if args.switch_shell:
            serial = (output / 'serial.log').read_text(encoding='latin1')
            if not re.search(r'nova-wm: composed (?:[3-9]|[1-9]\d+) USER surfaces in Ring 3', serial):
                raise AssertionError('no acknowledged generic frame with desktop, launcher and client')
            guest.shot(str(output / 'explorer-restored.png'))
    finally:
        guest.close()


if __name__ == '__main__':
    main()
