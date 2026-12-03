#!/usr/bin/env python3
"""Exercise fast user switching from the native Start account menu."""

import argparse
from pathlib import Path
import re
import time

from wm_process_isolation import visible_pixel
from wm_scene import CLAIM, Nova, RTC, serial_text, wait_serial

PASSWORD = 'Switch-33'


def expect(output, offset, pattern):
    return wait_serial(output, offset, f'missing {pattern}', re.compile(pattern).search, 85)


def search(guest, query):
    guest.qmp.key('meta_l', 's')
    time.sleep(1)
    guest.qmp.type(query + '\n')


def choose_other_account(guest, screenshot):
    guest.qmp.key('meta_l')
    x, y = visible_pixel(guest, screenshot, (106, 74, 200))
    guest.click(x, y)
    time.sleep(0.8)
    # Settings, Lock, Sign out, and the one other account.
    for _ in range(4):
        guest.qmp.key('down')
        time.sleep(0.15)
    guest.qmp.key('ret')


def replay(guest, output):
    expect(output, 0, CLAIM.pattern)
    expect(output, 0, r'nova-wm: composed [3-9] USER surfaces')
    search(guest, 'switchtest')
    expect(output, 0, r'\[UAC\] Consent prompt for .*switchtest\.exe')
    guest.qmp.key('alt', 'y')
    expect(output, 0, r'switchtest: add the account in Settings')

    offset = len(serial_text(output))
    search(guest, 'add an account')
    expect(output, offset, r'\[UAC\] Consent prompt for .*settings\.exe')
    guest.qmp.key('alt', 'y')
    expect(output, offset, r'settings\.exe runs as administrator')
    time.sleep(1)
    guest.qmp.type(f'novaswitch\t{PASSWORD}\t{PASSWORD}\n')
    expect(output, offset, r'\[ACCT\] Account novaswitch added .*standard user')
    expect(output, offset, r'switchtest: switch to novaswitch')
    guest.qmp.key('alt', 'f4')

    offset = len(serial_text(output))
    choose_other_account(guest, output / 'first-account.png')
    expect(output, offset, r'\[LOGON\] Sign-in screen \(novaswitch\)')
    guest.qmp.type('wrong-one\n')
    expect(output, offset, r'\[LOGON\] Wrong password for novaswitch')
    time.sleep(3)
    signed_in = len(serial_text(output))
    guest.qmp.type(PASSWORD + '\n')
    expect(output, signed_in, r'\[LOGON\] Switched to novaswitch')
    expect(output, signed_in, r'switchtest: switch back')
    expect(output, signed_in, r'nova-wm: composed [3-9] USER surfaces')

    offset = len(serial_text(output))
    choose_other_account(guest, output / 'other-account.png')
    expect(output, offset, r'\[LOGON\] Sign-in screen \((?!novaswitch\))[^)]+\)')
    guest.qmp.key('ret')
    expect(output, offset, r'switchtest: \d+ passed, 0 failed')
    print('PASS native Start account menu and session lifetime')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    guest = Nova(str(args.image.resolve()), work=str(output), open_terminal=False, boot_timeout=360,
                 vga=('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080'), extra_args=RTC)
    try:
        replay(guest, output)
    except (RuntimeError, AssertionError):
        guest.shot(str(output / 'failure.png'))
        raise
    finally:
        guest.close()


if __name__ == '__main__':
    main()
