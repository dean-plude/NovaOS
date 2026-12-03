#!/usr/bin/env python3
"""Replay the M7 process lifetime checks on a modular NovaOS image."""
import argparse
from pathlib import Path
import subprocess

from wm_scene import Nova, RTC


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    fixture = Path(__file__).with_name('fixtures') / 'wm-process-isolation.c'
    executable = output / 'wmisolate.exe'
    subprocess.run(['x86_64-w64-mingw32-gcc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-O2', str(fixture), '-o', str(executable), '-luser32'], check=True)
    vga = ('-vga', 'none', '-device', 'VGA,vgamem_mb=8,xres=1920,yres=1080')
    guest = Nova(str(args.image.resolve()), work=str(output), vga=vga,
                 extra_args=RTC, boot_timeout=360,
                 puts=[(str(executable), r'C:\Tests\wmisolate.exe')])
    try:
        log, completed = guest.run(r'C:\Tests\wmisolate.exe', 120)
        print(log)
        if not completed or 'wm-isolation: PASS process lifetime' not in log:
            guest.shot(str(output / 'failure.png'))
            raise AssertionError('M7 process isolation replay did not complete')
    finally:
        guest.close()


if __name__ == '__main__':
    main()
