"""tools/ci/build_catalog.py: the App Store catalog built from its listings
and the app corpus's STORE blocks; schema 2 from the nightly badges."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'ci'))
import build_catalog  # noqa: E402


class App:
    def __init__(self, name, file, store=None, url=None, listing=None):
        self.name, self.file, self.store, self.url, self.listing = name, file, store, url, listing


def entry(name, **kw):
    e = {'name': name, 'publisher': 'P', 'summary': 'S', 'category': 'utilities',
         'url': f'https://example.org/{name}.zip', 'file': f'{name}.zip', 'kind': 'archive', 'dest': name,
         'size_mb': 1, 'note': 'N', 'label': name[:2], 'color': '#123456'}
    e.update(kw)
    return e


LISTINGS = {'schema_version': 1, 'apps': [entry('Git'), entry('Mesa 3D', category='runtimes'),
                                          entry('OpenTyrian', category='media', store_category='games')]}


class BuildCatalogTests(unittest.TestCase):
    def test_repository_catalog_is_up_to_date_and_every_rated_program_listed(self):
        r = subprocess.run([sys.executable, str(ROOT / 'tools' / 'ci' / 'build_catalog.py'), '--check'],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_store_blocks_follow_the_listings(self):
        block = entry('Chocolate Doom', category='media')
        del block['name']
        apps = [App('MinGit', '050-mingit.py', url='https://example.org/mingit.zip', listing='Git'),
                App('Chocolate Doom', '930-doom.py', store='Chocolate Doom',
                    url='https://example.org/Chocolate Doom.zip', listing=block)]
        doc = build_catalog.build(LISTINGS, apps)
        self.assertEqual([e['name'] for e in doc['apps']], ['Git', 'Mesa 3D', 'OpenTyrian', 'Chocolate Doom'])
        self.assertEqual(doc['schema_version'], 1)

    def test_bad_store_blocks_are_refused(self):
        dup = App('Git', '050-git.py', listing=entry('git'))
        with self.assertRaisesRegex(ValueError, 'two App Store entries'):
            build_catalog.build(LISTINGS, [dup])
        short = App('X', '999-x.py', listing={'name': 'X', 'url': 'https://example.org/x.zip'})
        with self.assertRaisesRegex(ValueError, 'lacks'):
            build_catalog.build(LISTINGS, [short])
        other = App('Y', '999-y.py', store='Y', url='https://example.org/other.zip', listing=entry('Y'))
        with self.assertRaisesRegex(ValueError, 'download'):
            build_catalog.build(LISTINGS, [other])

    def test_rated_programs_need_a_listing(self):
        apps = [App('MinGit', '050-mingit.py', url='https://example.org/mingit.zip'),
                App('Tool', '060-tool.py', url='https://example.org/tool.zip'),
                App('Screens', '800-screens.py', url='https://example.org/s.zip', listing=False),
                App('OpenTyrian', '930-opentyrian.py', url='https://example.org/OpenTyrian.zip'),
                App('Typo', '940-typo.py', url='https://example.org/t.zip', listing='No Such App')]
        rated = {f: {'rating': 'Gold'} for f in ('050-mingit.py', '800-screens.py', '930-opentyrian.py')}
        bad = dict(build_catalog.unlisted(apps, LISTINGS['apps'], rated))
        self.assertEqual(sorted(bad), ['050-mingit.py', '940-typo.py'])
        apps[0].listing = 'Git'
        self.assertNotIn('050-mingit.py', dict(build_catalog.unlisted(apps, LISTINGS['apps'], rated)))

    def test_compatibility_lines(self):
        with tempfile.TemporaryDirectory() as d:
            Path(d, 'a.md').write_text(
                'program: **A**\nrating: Gold\nworks: Opens [files](x.md) with `-o`\nproblems: —\n'
                'checked: nightly corpus ([`930-opentyrian.py`](../tests/appcorpus/930-opentyrian.py))\n')
            Path(d, 'b.md').write_text('program: B\nrating: pending\nchecked: tests/appcorpus/050-mingit.py\n')
            info = build_catalog.compat(d)
        self.assertEqual(info, {'930-opentyrian.py': {'rating': 'Gold', 'works': 'Opens files with -o'}})

    def test_schema_2(self):
        catalog = build_catalog.build(LISTINGS, [])
        apps = [App('OpenTyrian', '930-opentyrian.py', store='OpenTyrian'),
                App('MinGit', '050-mingit.py', listing='Git')]
        info = {'930-opentyrian.py': {'rating': 'Gold', 'works': 'Plays', 'problems': 'Slow'},
                '050-mingit.py': {'rating': 'Platinum', 'works': 'Clones'}}
        badges = {'schema_version': 1, 'date': '2026-12-15', 'commit': 'abc1234', 'run': 'r',
                  'apps': [{'name': 'OpenTyrian', 'result': 'passed', 'rating': 'Gold',
                            'icon': 'icons/opentyrian.1.png', 'screenshot': 'screenshots/opentyrian.2.png'},
                           {'name': 'Git', 'result': 'failed', 'rating': 'Platinum'}]}
        previous = {'schema_version': 2, 'apps': [{'name': 'Git', 'tested': '2026-12-13', 'failed_nights': 1}]}
        doc = build_catalog.schema2(catalog, apps, badges, info, previous)
        self.assertEqual((doc['schema_version'], doc['date'], doc['commit']), (2, '2026-12-15', 'abc1234'))
        by = {e['name']: e for e in doc['apps']}
        t = by['OpenTyrian']
        self.assertEqual((t['category'], t['rating'], t['result'], t['tested']), ('games', 'Gold', 'passed', '2026-12-15'))
        self.assertNotIn('store_category', t)
        self.assertEqual((t['icon'], t['screenshots'], t['works'], t['problems']),
                         ('icons/opentyrian.1.png', ['screenshots/opentyrian.2.png'], 'Plays', 'Slow'))
        g = by['Git']
        self.assertEqual((g['result'], g['tested'], g['failed_nights'], g['works']),
                         ('failed', '2026-12-13', 2, 'Clones'))
        self.assertTrue(by['Mesa 3D']['hidden'])
        self.assertNotIn('rating', by['Mesa 3D'])
        # without badges (no nightly yet) the entries and ratings still come through
        self.assertEqual(build_catalog.schema2(catalog, apps, None, info)['apps'][0]['rating'], 'Platinum')

    def test_schema_2_from_the_repository(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d, 'catalog-2.json')
            r = subprocess.run([sys.executable, str(ROOT / 'tools' / 'ci' / 'build_catalog.py'), '--schema', '2',
                                '--badges', str(Path(d, 'missing.json')), '--out', str(out)],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            doc = json.loads(out.read_text())
        one = json.loads((ROOT / 'userland' / 'store' / 'catalog.json').read_text())
        self.assertEqual(doc['schema_version'], 2)
        self.assertEqual([e['name'] for e in doc['apps']], [e['name'] for e in one['apps']])


if __name__ == '__main__':
    unittest.main()
