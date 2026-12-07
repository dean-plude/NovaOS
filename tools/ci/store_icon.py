#!/usr/bin/env python3
"""Each corpus program's icon, for the App Store (the redesign's app pictures).

    tools/ci/store_icon.py --only NAMES --cache DIR --out DIR

For each selected corpus program (tests/appcorpus) that starts a windowed
program, finds that program's .exe in its download (already in the
corpus's download cache, so nothing is fetched again), takes the largest
image of its first icon group and writes it as OUT/store-icons/NAME.png
(128x128, NAME the program's name in lower case, as its screenshot
NAME.png beside it).  A zip is read directly; anything else (an
installer, a .7z, an MSI) is unpacked with 7-Zip.  tools/ci/store_badges.py
publishes the icons with the badges.  A program whose .exe cannot be found
or has no icon gets none: the Store keeps its letter tile."""
import argparse
import io
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

ICON = 128              # pixels: the Store draws at most 96 logical (88 on an app page)
RT_ICON, RT_GROUP_ICON = 3, 14


def _resources(pe):
    """(section data, resource directory RVA, its file offset) of PE bytes @pe, or None"""
    if pe[:2] != b'MZ' or len(pe) < 0x40:
        return None
    off = struct.unpack_from('<I', pe, 0x3C)[0]
    if pe[off:off + 4] != b'PE\0\0':
        return None
    nsec, opt = struct.unpack_from('<H', pe, off + 6)[0], struct.unpack_from('<H', pe, off + 20)[0]
    o = off + 24
    magic = struct.unpack_from('<H', pe, o)[0]
    dirs = o + (112 if magic == 0x20B else 96)
    rva, size = struct.unpack_from('<II', pe, dirs + 2 * 8)
    if not rva or not size:
        return None
    sections = []
    for i in range(nsec):
        s = o + opt + 40 * i
        vsize, vaddr, rawsize, rawptr = struct.unpack_from('<IIII', pe, s + 8)
        sections.append((vaddr, max(vsize, rawsize), rawptr))

    def to_off(r):
        for vaddr, vsize, rawptr in sections:
            if vaddr <= r < vaddr + vsize:
                return rawptr + r - vaddr
        raise ValueError('RVA outside the sections')
    return to_off, to_off(rva)


def _entries(pe, base, d):
    n = sum(struct.unpack_from('<HH', pe, d + 12))
    for i in range(n):
        name, ptr = struct.unpack_from('<II', pe, d + 16 + 8 * i)
        yield name, ptr


def _find(pe, base, d, want):
    """The subdirectory or data entry of directory @d for id @want (None: the first)"""
    for name, ptr in _entries(pe, base, d):
        if want is None or (not name & 0x80000000 and name == want):
            return ptr
    return None


def _leaf(pe, base, ptr):
    """Bytes of a resource whose type/name directory pointer is @ptr (its first language)"""
    while ptr & 0x80000000:
        ptr = _find(pe, base, base + (ptr & 0x7FFFFFFF), None)
        if ptr is None:
            return None
    return ptr


def icon_from_pe(pe):
    """The first icon group of PE bytes @pe as .ico bytes, or None"""
    try:
        res = _resources(pe)
        if not res:
            return None
        to_off, base = res
        groups = _find(pe, base, base, RT_GROUP_ICON)
        icons = _find(pe, base, base, RT_ICON)
        if groups is None or icons is None or not groups & 0x80000000 or not icons & 0x80000000:
            return None

        def data(entry):
            rva, size = struct.unpack_from('<II', pe, base + entry)
            o = to_off(rva)
            return pe[o:o + size]
        first = next(iter(_entries(pe, base, base + (groups & 0x7FFFFFFF))))[1]
        group = data(_leaf(pe, base, first))
        count = struct.unpack_from('<H', group, 4)[0]
        images, head = [], []
        for i in range(count):
            w, h, colors, _, planes, bpp, size, ident = struct.unpack_from('<BBBBHHIH', group, 6 + 14 * i)
            ptr = _find(pe, base, base + (icons & 0x7FFFFFFF), ident)
            if ptr is None:
                continue
            img = data(_leaf(pe, base, ptr))
            head.append((w, h, colors, planes, bpp, len(img)))
            images.append(img)
        if not images:
            return None
        out = io.BytesIO()
        out.write(struct.pack('<HHH', 0, 1, len(images)))
        offset = 6 + 16 * len(images)
        for (w, h, colors, planes, bpp, size) in head:
            out.write(struct.pack('<BBBBHHII', w, h, colors, 0, planes, bpp, size, offset))
            offset += size
        for img in images:
            out.write(img)
        return out.getvalue()
    except (struct.error, ValueError, StopIteration, TypeError):
        return None


def icon_png(ico, path):
    """The largest image of .ico bytes @ico as an ICONxICON PNG at @path; False if it can't be read"""
    from PIL import Image
    try:
        im = Image.open(io.BytesIO(ico))
        sizes = sorted(im.info.get('sizes', [im.size]), key=lambda s: s[0] * s[1])
        im.size = sizes[-1]
        im = im.convert('RGBA')
        im.load()
    except Exception:
        return False
    if im.size != (ICON, ICON):
        im = im.resize((ICON, ICON), Image.LANCZOS)
    path.parent.mkdir(parents=True, exist_ok=True)
    im.save(path, optimize=True)
    return True


HELPERS = {'cmd.exe', 'msiexec.exe', 'spooltest.exe', '7z.exe', 'soundtest.exe'}


def exe_names(app, catalog=None):
    """The .exe files that may be @app's program: its App Store entry's
    "exe", then those its tests start (not installers or the corpus's helpers)"""
    names = []
    entry = None
    if catalog is not None:
        from store_badges import store_name
        name = store_name(app, catalog)
        entry = next((e for e in catalog['apps'] if e['name'] == name), None) if name else None
    if entry and (entry.get('exe') or '').lower().endswith('.exe'):
        names.append(re.split(r'[\\/]', entry['exe'])[-1].lower())
    download = (app.url or '').split('?')[0].rstrip('/').removesuffix('/download').rsplit('/', 1)[-1].lower()
    for t in app.tests:
        for m in re.finditer(r'([^\\/" ]+\.exe)\b', getattr(t, 'cmd', '') or '', re.I):
            n = m.group(1).lower()
            if n not in names and n not in HELPERS and 'setup' not in n and n != download:
                names.append(n)
    return names


def find_exe(archive, names, work, direct=False):
    """Bytes of the first of @names inside download @archive (@direct: the
    download is the program itself), or None"""
    if direct:
        return Path(archive).read_bytes()
    if zipfile.is_zipfile(archive):
        with zipfile.ZipFile(archive) as z:
            members = {m.filename.rsplit('/', 1)[-1].lower(): m for m in z.infolist() if not m.is_dir()}
            for n in names:
                if n in members:
                    return z.read(members[n])
        return None
    if not shutil.which('7z'):
        return None
    dest = Path(work) / 'unpacked'
    shutil.rmtree(dest, ignore_errors=True)
    subprocess.run(['7z', 'x', '-y', f'-o{dest}', archive], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    found = {p.name.lower(): p for p in sorted(dest.rglob('*')) if p.is_file()}
    for n in names:
        if n in found:
            return found[n].read_bytes()
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--only', required=True)
    ap.add_argument('--cache', required=True)
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    import appcorpus
    import json
    catalog = json.loads((HERE.parents[1] / 'userland' / 'store' / 'catalog.json').read_text())
    out = Path(a.out) / 'store-icons'
    for app in appcorpus.selected_apps(appcorpus.APPS, a.only):
        names = exe_names(app, catalog)
        if not names or not app.url:
            continue
        try:
            archive = appcorpus.fetch(app.url, a.cache, app.mutable, app.version)
            with tempfile.TemporaryDirectory() as work:
                pe = find_exe(archive, names, work, app.unpack == 'exe')
            ico = icon_from_pe(pe) if pe else None
            done = ico and icon_png(ico, out / (app.name.lower() + '.png'))
        except Exception as e:               # (an icon is a nicety: never fail the job for it)
            done = False
            print(f'{app.name}: {e}')
        print(f'{app.name}: {"icon from " + names[0] if done else "no icon"}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
