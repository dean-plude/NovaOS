#!/usr/bin/env python3
"""Check the canonical Win32 imports of built modular desktop programs."""
import argparse
import json
from pathlib import Path
import re
import subprocess


def pe_imports(path):
    imports = subprocess.run(
        ['x86_64-w64-mingw32-objdump', '-p', str(path)],
        check=True, text=True, capture_output=True,
    ).stdout
    libraries = {name.lower() for name in re.findall(r'DLL Name: (\S+)', imports)}
    return imports, libraries


def verify_application(path):
    imports, libraries = pe_imports(path)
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


def verify_compositor(path):
    root = Path(__file__).resolve().parents[2]
    manifest = json.loads((root / 'userland/programs/nova-wm.json').read_text())
    sources = set(manifest['sources'] + manifest['surface_sources'])
    transitional = set(manifest['migration_sources'])
    if sources & transitional or any(source.startswith('kernel/apps/') for source in sources):
        raise AssertionError('the dedicated compositor link graph contains a transitional painter')
    _, libraries = pe_imports(path)
    if unexpected := libraries - {'msvcrt.dll', 'ntdll.dll', 'kernel32.dll'}:
        raise AssertionError(f'{path}: unexpected compositor libraries {sorted(unexpected)}')
    binary = path.read_bytes()
    if (b'USER surfaces in Ring 3' not in binary or b'Win32 windows, %s, scene' in binary or
            b'nova-wm: painted ' in binary):
        raise AssertionError(f'{path}: native application painter replay is present or the surface renderer is missing')
    print(f'PASS {path.name}: generic surface composition with no transitional painter link dependencies')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executables', nargs='*', type=Path)
    parser.add_argument('--compositor', type=Path, help='nova-wm.exe from the dedicated surface build')
    args = parser.parse_args()
    if not args.executables and not args.compositor:
        parser.error('supply application PEs or --compositor')
    for path in args.executables:
        verify_application(path)
    if args.compositor:
        verify_compositor(args.compositor)


if __name__ == '__main__':
    main()
