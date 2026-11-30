#!/usr/bin/env python3
"""Check the canonical Win32 imports of built modular desktop programs."""
import argparse
from pathlib import Path
import re
import subprocess


def verify_application(path):
    imports = subprocess.run(
        ['x86_64-w64-mingw32-objdump', '-p', str(path)],
        check=True, text=True, capture_output=True,
    ).stdout
    libraries = {name.lower() for name in re.findall(r'DLL Name: (\S+)', imports)}
    expected = {'user32.dll', 'gdi32.dll'}
    if path.name.lower() == 'photos.exe':
        expected.add('gdiplus.dll')
    missing = expected - libraries
    if missing:
        raise AssertionError(f'{path}: missing canonical import libraries {sorted(missing)}')
    for operation in ('CreateWindowEx', 'GetMessage', 'DispatchMessage', 'BeginPaint', 'EndPaint'):
        if not re.search(rf'\b{operation}[AW]?\b', imports):
            raise AssertionError(f'{path}: missing Win32 operation {operation}')
    if re.search(r'\bNtNova(?:Gui|Wm|Display)\w*\b', imports):
        raise AssertionError(f'{path}: imports a private rendering control syscall')
    print(f'PASS {path.name}: canonical Win32 window, input and painting imports')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executables', nargs='+', type=Path)
    args = parser.parse_args()
    for path in args.executables:
        verify_application(path)


if __name__ == '__main__':
    main()
