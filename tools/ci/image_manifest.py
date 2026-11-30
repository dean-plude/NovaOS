#!/usr/bin/env python3
"""Stamp and verify the exact image shared by all jobs in this workflow run."""
import argparse
import hashlib
import json
from pathlib import Path

FILES = ('nova.img', 'nova.iso', 'kernel.elf', 'bootx64.efi')
PROFILES = ('dedicated', 'transitional', 'legacy')


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def build_profile(cache):
    options = dict(line.split(':BOOL=', 1) for line in cache.read_text().splitlines()
                   if line.startswith('NOVA_WM_') and ':BOOL=' in line)
    scene = options.get('NOVA_WM_SCENE_TEST')
    surfaces = options.get('NOVA_WM_SURFACES_ONLY')
    if scene not in ('ON', 'OFF') or surfaces not in ('ON', 'OFF') or (surfaces == 'ON' and scene != 'ON'):
        raise ValueError('invalid desktop build options in CMake cache')
    if any(value != 'OFF' for name, value in options.items()
           if name not in ('NOVA_WM_SCENE_TEST', 'NOVA_WM_SURFACES_ONLY')):
        raise ValueError('diagnostic desktop build cannot be stamped for production or regression jobs')
    if surfaces == 'ON':
        return 'dedicated'
    return 'transitional' if scene == 'ON' else 'legacy'


def stamp(directory, sha, profile=None):
    root = Path(directory)
    actual = build_profile(root / 'CMakeCache.txt')
    if profile is not None and actual != profile:
        raise ValueError(f'expected desktop profile {profile}, built {actual}')
    data = {'commit': sha, 'desktop_profile': actual, 'files': {name: digest(root / name) for name in FILES}}
    (root / 'ci-image.json').write_text(json.dumps(data, indent=2) + '\n')


def verify(directory, sha, profile=None, files=FILES):
    root = Path(directory)
    data = json.loads((root / 'ci-image.json').read_text())
    if data['commit'] != sha or set(data['files']) != set(FILES):
        raise ValueError('image provenance differs from the checked-out commit')
    actual = data.get('desktop_profile')
    if actual not in PROFILES or (profile is not None and actual != profile):
        raise ValueError(f'image desktop profile differs: expected {profile or PROFILES}, got {actual}')
    for name in files:
        if data['files'][name] != digest(root / name):
            raise ValueError(f'image checksum differs: {name}')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('mode', choices=('stamp', 'verify'))
    ap.add_argument('--directory', default='build')
    ap.add_argument('--sha', required=True)
    ap.add_argument('--profile', choices=PROFILES, required=True)
    ap.add_argument('--file', choices=FILES, action='append', dest='files',
                    help='verify one file from a release artifact (repeat for multiple files)')
    args = ap.parse_args()
    if args.mode == 'stamp':
        if args.files:
            ap.error('--file is available only in verify mode')
        stamp(args.directory, args.sha, args.profile)
    else:
        verify(args.directory, args.sha, args.profile, args.files or FILES)


if __name__ == '__main__':
    main()
