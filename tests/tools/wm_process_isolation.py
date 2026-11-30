#!/usr/bin/env python3
"""Replay the M7 process lifetime checks on a modular NovaOS image."""
import argparse
import re
from pathlib import Path
import subprocess
import time

from PIL import Image

from wm_scene import CLAIM, Nova, RTC, wait_serial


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


def replay_switch_shell(guest, output, native_shell):
    actions = (
        ('hide the transitional Terminal window', lambda vm: vm.qmp.key('meta_l', 'd')),
        ('alternate launcher ready', lambda vm: open_alternate_launcher(vm, output)),
        ('alternate client ready', lambda vm: exercise_client(vm, output)),
    )
    if native_shell:
        wait_serial(output, 0, 'native compositor did not present the session', CLAIM.search, 90)
        ready = re.compile(r'nova-wm: composed (?:[3-9]|[1-9]\d+) USER surfaces in Ring 3')
        wait_serial(output, 0, 'Explorer desktop and bars were not presented', ready.search, 90)
        guest.qmp.key('meta_l')
        time.sleep(1)
        guest.qmp.type('wmisolate\n')
        for marker, action in actions[1:]:
            wait_serial(output, 0, f'{marker} was not reported', lambda log: marker in log, 65)
            action(guest)
        wait_serial(output, 0, 'File Explorer did not show a window without the shell',
                    lambda text: 'wm-isolation: PASS File Explorer launch without a shell' in text, 65)
        guest.shot(str(output / 'without-shell.png'))
        log = wait_serial(output, 0, 'native Explorer was not restored',
                          lambda text: 'wm-isolation: PASS shell replacement' in text, 65)
        log = '\n'.join(line for line in log.splitlines() if 'wm-isolation:' in line)
        completed = True
    else:
        log, completed = guest.run(r'C:\Tests\wmisolate.exe --switch-shell', 240, acts=actions)
    print(log)
    if not completed or 'wm-isolation: PASS shell replacement' not in log:
        guest.shot(str(output / 'failure.png'))
        raise AssertionError('M7 shell replacement replay did not complete')
    serial = (output / 'serial.log').read_text(encoding='latin1')
    if not re.search(r'nova-wm: composed (?:[3-9]|[1-9]\d+) USER surfaces in Ring 3', serial):
        raise AssertionError('no acknowledged generic frame with desktop, launcher and client')
    guest.shot(str(output / 'explorer-restored.png'))


def terminate_from_console(guest, pid):
    # The compositor is intentionally protected against ordinary OpenProcess
    # termination. Use the guest's existing privileged diagnostic command.
    guest.qmp.key('meta_l')
    time.sleep(1)
    guest.qmp.type('terminal\n')
    time.sleep(2)
    guest.run('serial on', 15)
    log, completed = guest.run(f'taskkill /pid {pid}', 20)
    if not completed or 'Sent termination signal' not in log:
        raise AssertionError(f'could not terminate PID {pid} from the diagnostic console: {log}')


def replay_process_lifetime(guest, output):
    guest.run(r'start C:\Tests\wmisolate.exe', 20)
    for role in ('Explorer', 'compositor'):
        marker = re.compile(rf'wm-isolation: terminate {role} PID (\d+)')
        log = wait_serial(output, 0, f'no termination request for {role}', marker.search, 60)
        terminate_from_console(guest, marker.search(log)[1])
    marker = re.compile(r'wm-isolation: PASS compositor \d+ restarted as \d+')
    wait_serial(output, 0, 'compositor did not restart with live clients', marker.search, 45)
    capture_restored_surfaces(guest, output)
    log = wait_serial(output, 0, 'process lifetime replay did not complete',
                      lambda text: 'wm-isolation: PASS process lifetime' in text, 45)
    print('\n'.join(line for line in log.splitlines() if 'wm-isolation:' in line))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--switch-shell', action='store_true',
                        help='exercise the alternate launcher and restore Explorer')
    parser.add_argument('--native-shell', action='store_true',
                        help='launch the shell replacement fixture through native Explorer Start')
    args = parser.parse_args()
    if args.native_shell and not args.switch_shell:
        parser.error('--native-shell requires --switch-shell')
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    fixture = Path(__file__).with_name('fixtures') / 'wm-process-isolation.c'
    executable = output / 'wmisolate.exe'
    native_flags = ['-DNOVA_NATIVE_SHELL_REPLAY', '-mwindows'] if args.native_shell else []
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-O2', *native_flags, str(fixture), '-o', str(executable), '-luser32',
                    '-ladvapi32'], check=True)
    vga = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
    destination = r'C:\Programs\wmisolate.exe' if args.native_shell else r'C:\Tests\wmisolate.exe'
    guest = Nova(str(args.image.resolve()), work=str(output), vga=vga,
                 extra_args=RTC, boot_timeout=360, open_terminal=not args.native_shell,
                 puts=[(str(executable), destination)])
    try:
        if args.switch_shell:
            replay_switch_shell(guest, output, args.native_shell)
        else:
            replay_process_lifetime(guest, output)
    except (RuntimeError, AssertionError):
        guest.shot(str(output / 'failure.png'))
        raise
    finally:
        guest.close()


if __name__ == '__main__':
    main()
