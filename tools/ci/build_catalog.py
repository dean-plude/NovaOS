#!/usr/bin/env python3
"""The App Store's catalog, built from its listings and the app corpus.

    tools/ci/build_catalog.py               write userland/store/catalog.json
    tools/ci/build_catalog.py --check       fail if it is out of date, or a rated
                                            corpus program has no listing
    tools/ci/build_catalog.py --schema 2 --badges BADGES.json
                              [--previous CATALOG-2.json] --out CATALOG-2.json

A program's listing is either a hand-written entry in
userland/store/listings.json (runtimes, helpers, programs the nightly
corpus does not test) or the STORE block of its corpus test
(tests/appcorpus/*.py): a dict in the catalog's own format, which goes
into the catalog after the hand-written entries, in test-file order.
`name` may be left out of a STORE block (the test's store= name, else
its program's name).  A test whose program is listed under another name
than its own (MinGit as "Git") sets STORE to that name; a test that is
not of a Store program sets STORE = False.

userland/store/catalog.json (schema 1, what every NovaOS release reads)
is generated and committed; CI's Checks job runs --check, which also
fails when a corpus test with a rating in docs/compatibility/ has no
listing, so a program that passes cannot be left out of the Store.

The nightly workflow writes schema 2 (--schema 2): the same entries with
what the nightly run learned about each program (rating, the date it last
passed, icon and screenshot when the badges name them, what works and
what doesn't from docs/compatibility/) and publishes it on the
store-badges branch as catalog-2.json.  docs/app-store-catalog.md
describes both."""
import argparse
import json
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
LISTINGS = ROOT / 'userland' / 'store' / 'listings.json'
CATALOG = ROOT / 'userland' / 'store' / 'catalog.json'
COMPAT = ROOT / 'docs' / 'compatibility'
RATINGS = ('Platinum', 'Gold', 'Silver', 'Bronze', 'Borked')

SCHEMA1_APPS, SCHEMA1_BYTES = 256, 512 * 1024        # userland/programs/appstore/store_catalog.h, in every release
SCHEMA2_APPS, SCHEMA2_BYTES = 1024, 2 * 1024 * 1024
SCHEMA1_REQUIRED = ('name', 'publisher', 'summary', 'category', 'url', 'file', 'kind',
                    'size_mb', 'note', 'label', 'color')


def load_apps():
    """The corpus programs (tools/appcorpus.py), each with .file and .listing"""
    sys.path.insert(0, str(ROOT / 'tools'))
    import appcorpus
    return appcorpus.APPS


def text(doc):
    """@doc as the catalog's file text"""
    return json.dumps(doc, indent=2, ensure_ascii=False) + '\n'


def listing_name(app, entries):
    """The catalog name @app's test is listed under; None when it has no
    listing, False when its test says it is not a Store program"""
    lst = getattr(app, 'listing', None)
    if lst is False:
        return False
    if isinstance(lst, str):
        return lst
    if isinstance(lst, dict):
        return lst.get('name') or app.store or app.name
    names = {e['name'].lower(): e['name'] for e in entries}
    if app.store:
        return names.get(app.store.lower())
    by_url = [e['name'] for e in entries if e.get('url') == app.url]
    if len(by_url) == 1:
        return by_url[0]
    return names.get(app.name.lower())


def build(listings, apps):
    """The schema 1 catalog: @listings' entries, then the corpus tests' STORE blocks"""
    entries = [dict(e) for e in listings['apps']]
    for app in apps:
        lst = getattr(app, 'listing', None)
        if lst is None or lst is False:
            continue
        if isinstance(lst, str):
            continue
        if not isinstance(lst, dict):
            raise ValueError(f'tests/appcorpus/{app.file}: STORE must be a dict, a name or False')
        entry = {'name': lst.get('name') or app.store or app.name}
        entry.update((k, v) for k, v in lst.items() if k != 'name')
        missing = [k for k in SCHEMA1_REQUIRED if k not in entry]
        if missing:
            raise ValueError(f'tests/appcorpus/{app.file}: STORE lacks {", ".join(missing)}')
        if app.store and app.store.lower() == entry['name'].lower() and entry['url'] != app.url:
            raise ValueError(f'tests/appcorpus/{app.file}: STORE url is not the test\'s download {app.url}')
        entries.append(entry)
    seen = set()
    for e in entries:
        key = e['name'].lower()
        if key in seen:
            raise ValueError(f'two App Store entries are called "{e["name"]}"')
        seen.add(key)
    doc = {'schema_version': 1, 'apps': entries}
    if len(entries) > SCHEMA1_APPS or len(text(doc).encode()) > SCHEMA1_BYTES:
        raise ValueError(f'catalog.json would pass the {SCHEMA1_APPS}-program or 512 KiB limit of '
                         'released NovaOS; schema 1 must stay within them')
    return doc


def unlisted(apps, entries, rated):
    """Corpus tests with a rating in docs/compatibility/ whose program has
    no catalog entry: [(test file, why)]"""
    names = {e['name'].lower() for e in entries}
    out = []
    for app in apps:
        name = listing_name(app, entries)
        if name is False:
            continue
        if name is None:
            if app.file in rated:
                out.append((app.file, f'{app.name} is rated {rated[app.file]["rating"]} but has no '
                            'App Store listing'))
        elif name.lower() not in names:
            out.append((app.file, f'its STORE names "{name}", which the catalog does not have'))
    return out


def plain(s):
    """A docs/compatibility/ line as plain text (no Markdown links, bold or code)"""
    s = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', s)
    s = s.replace('**', '').replace('`', '')
    return ' '.join(s.split())


def compat(compat_dir=COMPAT):
    """{corpus test file: {rating, works, problems}} from docs/compatibility/*.md"""
    out = {}
    for f in sorted(Path(compat_dir).glob('*.md')):
        fields = {}
        for line in f.read_text().splitlines():
            if ':' in line:
                k, v = line.split(':', 1)
                fields.setdefault(k.strip(), v.strip())
        rating = fields.get('rating', '')
        if rating not in RATINGS:
            continue
        info = {'rating': rating}
        for k in ('works', 'problems'):
            v = plain(fields.get(k, ''))
            if v and v not in ('—', '-', 'None', 'none'):
                info[k] = v if len(v) <= 320 else v[:319].rsplit(' ', 1)[0] + '…'
        for test in re.findall(r'tests/appcorpus/([\w.+-]+\.py)', fields.get('checked', '')):
            out.setdefault(test, info)
    return out


def schema2(catalog, apps, badges, info, previous=None):
    """Schema 2: @catalog's entries with the nightly @badges, the
    compatibility @info and, for a program that failed, the last date it
    passed from the @previous schema 2 catalog"""
    by_badge = {b['name'].lower(): b for b in (badges or {}).get('apps', [])}
    before = {e['name'].lower(): e for e in (previous or {}).get('apps', [])}
    tests = {}
    for app in apps:
        name = listing_name(app, catalog['apps'])
        if name and app.file in info:
            tests.setdefault(name.lower(), info[app.file])
    date = (badges or {}).get('date')
    out = []
    for e in catalog['apps']:
        e = dict(e)
        key = e['name'].lower()
        e['category'] = e.pop('store_category', None) or e['category']
        if e['category'] == 'runtimes':
            e['hidden'] = True
        b, old, t = by_badge.get(key), before.get(key, {}), tests.get(key, {})
        rating = (b or {}).get('rating') or t.get('rating')
        if rating:
            e['rating'] = rating
        if b and b.get('result') == 'passed':
            e['result'], e['tested'] = 'passed', date
        elif b and b.get('result') == 'failed':
            e['result'] = 'failed'
            e['failed_nights'] = old.get('failed_nights', 0) + 1
            if old.get('tested'):
                e['tested'] = old['tested']
        elif old.get('tested'):
            e['tested'] = old['tested']
        if b and b.get('icon'):
            e['icon'] = b['icon']
        if b and b.get('screenshot'):
            e['screenshots'] = [b['screenshot']]
        for k in ('works', 'problems'):
            if t.get(k):
                e[k] = t[k]
        out.append(e)
    doc = {'schema_version': 2}
    for k in ('date', 'commit', 'run'):
        if (badges or {}).get(k):
            doc[k] = badges[k]
    doc['apps'] = out
    if len(out) > SCHEMA2_APPS or len(text(doc).encode()) > SCHEMA2_BYTES:
        raise ValueError('catalog-2.json passes its 1024-program or 2 MiB limit')
    return doc


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--schema', type=int, choices=(1, 2), default=1)
    ap.add_argument('--badges')
    ap.add_argument('--previous')
    ap.add_argument('--out')
    a = ap.parse_args(argv)
    apps = load_apps()
    try:
        catalog = build(json.loads(LISTINGS.read_text()), apps)
    except ValueError as e:
        print(f'build_catalog: {e}', file=sys.stderr)
        return 1
    if a.schema == 2:
        def read(p):
            try:
                return json.loads(Path(p).read_text()) if p else None
            except (OSError, ValueError) as e:
                print(f'build_catalog: {p}: {e}; going on without it')
                return None
        doc = schema2(catalog, apps, read(a.badges), compat(), read(a.previous))
        Path(a.out or 'catalog-2.json').write_text(text(doc))
        return 0
    rated = compat()
    if a.check:
        bad = 0
        if CATALOG.read_text() != text(catalog):
            print('userland/store/catalog.json is not what tools/ci/build_catalog.py builds from '
                  'userland/store/listings.json and the corpus tests\' STORE blocks: change those, '
                  'then run tools/ci/build_catalog.py', file=sys.stderr)
            bad = 1
        for f, why in unlisted(apps, catalog['apps'], rated):
            print(f'tests/appcorpus/{f}: {why}; give the test a STORE block (docs/app-store-catalog.md)',
                  file=sys.stderr)
            bad = 1
        return bad
    out = Path(a.out) if a.out else CATALOG
    out.write_text(text(catalog))
    print(f'{out}: {len(catalog["apps"])} programs')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
