#!/usr/bin/env python3
"""Install a package and remove its registration through native Settings."""

import argparse
from pathlib import Path
import re
import subprocess
import time

from wm_scene import CLAIM, Nova, RTC, serial_text, wait_serial

FULL = re.escape('NovaOS.PackageTest_1.0.0.0_x64__rtg2wbn51qgvw')
READY = re.compile(r'nova-wm: composed (?:[3-9]|[1-9]\d+) USER surfaces')


def expect(output, offset, pattern, timeout=45):
    return wait_serial(output, offset, f'missing {pattern}', re.compile(pattern).search, timeout)


def replay(guest, output, check_navigation):
    claim = expect(output, 0, CLAIM.pattern, 90)
    pid = re.search(r'Ring 3 presenter PID (\d+)', claim)[1]
    expect(output, 0, READY.pattern, 90)
    guest.qmp.key('meta_l')
    time.sleep(1)
    guest.qmp.type('wmpkgprobe\n')
    expect(output, 0, r'wm-installed-apps: requesting package installation')
    expect(output, 0, r'\[UAC\].*appx\.exe')
    guest.qmp.key('alt', 'y')
    expect(output, 0, r'wm-installed-apps: registered for current user', 90)
    guest.qmp.key('meta_l', 's')
    time.sleep(1)
    guest.qmp.type('NovaOS Package Test\n')
    expect(output, 0, r'wm-installed-apps: PASS packaged Start activation')
    expect(output, 0, r'\[SETTINGS\] Page: Apps')
    time.sleep(0.75)
    guest.shot(str(output / 'installed.png'))

    guest.qmp.key('down')
    guest.qmp.key('delete')
    prompt = rf'\[SETTINGS\] Apps: uninstall {FULL}\?'
    expect(output, 0, prompt)
    guest.qmp.key('esc')
    time.sleep(0.4)
    guest.shot(str(output / 'cancelled.png'))

    offset = len(serial_text(output))
    guest.qmp.key('delete')
    expect(output, offset, prompt)
    guest.qmp.key('ret')
    expect(output, offset, rf'\[SETTINGS\] Apps: {FULL} uninstalled \(0\)')
    time.sleep(0.7)
    guest.shot(str(output / 'uninstalled.png'))
    if check_navigation:
        guest.qmp.key('ctrl', 'f')
        guest.qmp.type('time format\n')
        expect(output, offset, r'\[SETTINGS\] Page: Time & language')
    guest.qmp.key('alt', 'f4')
    expect(output, offset, r'wm-installed-apps: PASS current-user package unregistered')
    expect(output, offset, rf'PID {pid}, detached\): nova-wm: composed \d+ USER surfaces')
    print(f'PASS native Installed apps, compositor PID {pid}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--wow64', action='store_true')
    parser.add_argument('--check-navigation', action='store_true')
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    fixture = Path(__file__).with_name('fixtures') / 'wm-installed-apps.c'
    binary = output / 'wmpkgprobe.exe'
    arch = 'i686' if args.wow64 else 'x86_64'
    subprocess.run([f'{arch}-w64-mingw32-gcc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-O2', '-mwindows', str(fixture), '-o', str(binary), '-lshell32', '-ladvapi32'],
                   check=True)
    guest = Nova(img=str(args.image.resolve()), work=str(output), open_terminal=False, boot_timeout=360,
                 vga=('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080'),
                 puts=[(str(binary), r'C:\Programs\wmpkgprobe.exe')], extra_args=RTC)
    try:
        replay(guest, output, args.check_navigation)
    except (RuntimeError, AssertionError):
        guest.shot(str(output / 'failure.png'))
        raise
    finally:
        guest.close()


if __name__ == '__main__':
    main()
