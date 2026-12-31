"""Run the native Store catalog parser and refresh logic on a host compiler."""
import copy
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class StoreCatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        compiler = shutil.which('cc')
        if not compiler:
            raise RuntimeError('A C compiler is required for the Store catalog tests')
        # Compile the production URL parser without the networking engine.
        http = (ROOT / 'kernel/net/http.c').read_text()
        url = http[http.index('bool NetParseUrl('):]
        (cls.work / 'url.c').write_text('#include <stdint.h>\n#undef __always_inline\n#include "kernel/net/net.h"\n#include "kernel/lib/string.h"\n' + url)
        cls.binary = cls.work / 'store-test'
        subprocess.run([compiler, '-std=c11', '-fcommon', '-fshort-wchar', '-ffunction-sections',
                        '-fdata-sections', '-Wall', '-Wextra', '-Wno-unused-parameter',
                        '-Werror=implicit-function-declaration', '-I' + str(ROOT),
                        '-I' + str(ROOT / 'kernel'), '-I' + str(ROOT / 'include'),
                        str(ROOT / 'tests/unit/store_catalog.c'), str(cls.work / 'url.c'),
                        '-fsanitize=undefined', '-Wl,--gc-sections', '-o', str(cls.binary)], check=True)
        cls.bundled = json.loads((ROOT / 'userland/store/catalog.json').read_text())
        cls.catalog = {'schema_version': 1, 'apps': [
            {'name': '7-Zip', 'publisher': 'Igor Pavlov', 'summary': 'File archiver',
             'category': 'utilities', 'url': 'https://www.7-zip.org/a/7z2603-x64.exe',
             'file': '7z2603-x64.exe', 'dest': None, 'exe': '7-Zip\\7zFM.exe',
             'kind': 'setup', 'size_mb': 2, 'note': 'Tested', 'label': '7z', 'color': '#256EB8'},
            {'name': 'Example Archive', 'publisher': 'Example', 'summary': 'Archive package',
             'category': 'media', 'url': 'https://example.org/app.zip', 'file': 'app.zip',
             'dest': 'Example', 'exe': 'Example\\**\\app.exe', 'kind': 'archive',
             'size_mb': 60, 'note': 'Testing pending', 'label': 'Ex', 'color': '#F07E1A'}]}

    def run_catalog(self, catalog, valid=True):
        p = self.work / 'candidate.json'
        p.write_bytes(catalog if isinstance(catalog, bytes) else json.dumps(catalog).encode())
        r = subprocess.run([str(self.binary), str(p)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0 if valid else 1, r.stderr)
        return r.stdout.splitlines()

    def test_bundled_catalog_preserves_apps(self):
        rows = self.run_catalog(self.bundled)
        self.assertEqual(rows, [str(len(self.bundled['apps']))] + [app['name'] for app in self.bundled['apps']])

    def test_edit_add_remove_reorder_and_empty_list(self):
        catalog = copy.deepcopy(self.catalog)
        catalog['apps'] = catalog['apps'][::-1]
        app = copy.deepcopy(catalog['apps'][0])
        app.update(name='New catalog-only app', file='new-app.zip')
        catalog['apps'].insert(0, app)
        catalog['apps'].pop()
        self.assertEqual(self.run_catalog(catalog)[1], 'New catalog-only app')
        self.run_catalog({'schema_version': 1, 'apps': []})

    def test_json_escapes_unicode_and_unknown_metadata(self):
        catalog = copy.deepcopy(self.catalog)
        catalog['apps'][0]['name'] = 'München "editor" 🚀'
        catalog['future_metadata'] = {'a': [True, False, None, -2.5e30]}
        catalog['apps'][0]['extra'] = {'nested': ['ok', {}]}
        self.assertEqual(self.run_catalog(catalog)[1], catalog['apps'][0]['name'])

    def test_malformed_truncated_duplicate_and_unsupported_schema(self):
        raw = json.dumps(self.catalog).encode()
        for value in [b'', b'{}', raw[:-1], raw + b'trailing', raw + b'\0',
                      raw.replace(b'7-Zip', b'\xc0\x80'),
                      raw.replace(b'7-Zip', b'\xed\xa0\x80'),
                      b'{"schema_version":1,"schema_version":1,"apps":[]}',
                      b'{"schema_version":1,"apps":[],}',
                      b'{"schema_version":1,"apps":[],"extra":[1,]}',
                      b'{"schema_version":1,"apps":[],"extra":"\\uD800"}',
                      b'{"schema_version":1,"apps":[],"extra":"\\u0000"}',
                      b'{"schema_version":01,"apps":[]}',
                      {'schema_version': 3, 'apps': []},
                      b'{"apps":[],"schema_version":1}']:
            with self.subTest(value=str(value)[:80]):
                self.run_catalog(value, False)
        self.run_catalog(raw.replace(b'"name": "7-Zip"', b'"name":"7-Zip","name":"other"'), False)

    def test_install_fields_paths_urls_and_limits(self):
        for field, value in [('category', 'unknown'), ('store_category', 'unknown'), ('store_category', ''),
                             ('kind', 'command'), ('color', '#xxx000'),
                             ('size_mb', -1), ('size_mb', 2**32), ('size_mb', 1.2),
                             ('file', '../evil.exe'), ('file', '\\evil.exe'), ('file', 'x" -oevil'),
                             ('dest', '..'), ('dest', 'elsewhere\\nested'), ('dest', None),
                             ('exe', '..\\evil.exe'), ('exe', 'C:\\evil.exe'),
                             ('system', '-oC:\\evil'), ('system', 'x64\\..\\evil.dll'),
                             ('system', 'x64\\good.dll>..\\evil'), ('system', 'x64\\good.dll -y'),
                             ('url', 'http://example.org/app.exe'), ('url', 'https://'), ('url', 'https:///missing-host'),
                             ('name', 'x' * 81), ('note', 'x' * 513), ('name', 'bad\nname')]:
            with self.subTest(field=field, value=value):
                catalog = copy.deepcopy(self.catalog)
                catalog['apps'][1][field] = value
                self.run_catalog(catalog, False)
        catalog = copy.deepcopy(self.catalog)
        del catalog['apps'][0]['url']
        self.run_catalog(catalog, False)
        catalog = copy.deepcopy(self.catalog)
        catalog['apps'].append(copy.deepcopy(catalog['apps'][0]))
        self.run_catalog(catalog, False)
        catalog['apps'][-1]['name'] = 'different name'
        self.run_catalog(catalog, False)  # download filename collision
        self.run_catalog(b' ' * (512 * 1024 + 1), False)
        catalog = copy.deepcopy(self.catalog)
        catalog['future'] = [[[[[[[[[[[[[[[[[[[]]]]]]]]]]]]]]]]]]]
        self.run_catalog(catalog, False)
        catalog = copy.deepcopy(self.catalog)
        catalog['apps'] = []
        for i in range(257):
            app = copy.deepcopy(self.catalog['apps'][0])
            app.update(name=f'App {i}', file=f'app{i}.exe')
            catalog['apps'].append(app)
        self.run_catalog(catalog, False)

    def test_search_path(self):
        catalog = copy.deepcopy(self.catalog)
        catalog['apps'][1]['path'] = 'Example\\bin'
        self.run_catalog(catalog)
        catalog['apps'][1]['path'] = 'example'
        self.run_catalog(catalog)
        catalog['apps'][1]['path'] = None
        self.run_catalog(catalog)
        for value in ['Other\\bin', 'ExampleX\\bin', 'Example\\..\\..\\Windows', 'Example\\a;C:\\evil',
                      'Example\\%TEMP%', 'Example\\', 'Example/bin', 'C:\\Example', '\\Example', '', 7]:
            with self.subTest(path=value):
                bad = copy.deepcopy(catalog)
                bad['apps'][1]['path'] = value
                self.run_catalog(bad, False)
        bad = copy.deepcopy(catalog)                      # (only for an unpacked program)
        bad['apps'][0]['path'] = '7-Zip'
        self.run_catalog(bad, False)

    def test_winget_id_and_version(self):
        catalog = copy.deepcopy(self.catalog)
        catalog['apps'][0].update(id='7zip.7zip', version='24.08')
        catalog['apps'][1].update(id=None, version=None)
        self.run_catalog(catalog)
        for value in ['7zip', '.7zip', '7zip.', '7zip..x', 'a b.c', 'a\\b.c', 'a*.b', 'a.' + 'x' * 33,
                      '.'.join(['a'] * 9), '', 7]:
            with self.subTest(id=value):
                bad = copy.deepcopy(catalog)
                bad['apps'][1]['id'] = value
                self.run_catalog(bad, False)
        bad = copy.deepcopy(catalog)
        bad['apps'][1]['id'] = '7ZIP.7zip'               # (unique, ignoring case)
        self.run_catalog(bad, False)
        bad = copy.deepcopy(catalog)
        bad['apps'][1]['version'] = 'x' * 65
        self.run_catalog(bad, False)

    def run_requires(self, catalog, valid=True):
        p = self.work / 'requires.json'
        p.write_text(json.dumps(catalog))
        r = subprocess.run([str(self.binary), str(p), 'requires'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0 if valid else 1, r.stderr)
        return dict(line.split(':', 1) for line in r.stdout.splitlines())

    def run_mode(self, text, mode):
        p = self.work / f'{mode}.txt'
        p.write_text(text)
        r = subprocess.run([str(self.binary), str(p), mode], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout.splitlines()

    def test_version_order(self):
        # winget's order (store_version_cmp, shared with winget.exe's vcmp)
        pairs = [('1.10', '1.9', '1'), ('1.0-beta', '1.0', '-1'), ('v2.0', '2.0', '0'),
                 ('24.09', '24.08', '1'), ('1.0', '1.0.1', '-1'), ('2.45.2', '2.45.2', '0')]
        self.assertEqual(self.run_mode(''.join(f'{a} {b}\n' for a, b, _ in pairs), 'versions'),
                         [want for _, _, want in pairs])

    def test_my_apps_updates(self):
        # Installing records the catalog's version in winget's key; an older
        # recorded version makes Update the button and the row's line say so;
        # no catalog version (or no record) means no update; the Updates page
        # lists exactly the apps with one
        app = {'name': 'Port Tool', 'publisher': 'P', 'summary': 's', 'category': 'utilities',
               'url': 'https://example.org/p.exe', 'file': 'p.exe', 'dest': None, 'exe': None,
               'kind': 'portable', 'size_mb': 1, 'note': 'n', 'label': 'P', 'color': '#112233',
               'id': None, 'version': '2.0'}
        other = dict(app, name='No Version', file='q.exe', id='Pub.Q', version=None)
        rows = self.run_mode(json.dumps({'schema_version': 1, 'apps': [app, other]}), 'updates')
        self.assertEqual(rows, [
            'Port Tool: before=0 key=Store.PortTool version=2.0 source=novaos installed=0 old=1 button=5 '
            'line=Update available: 2.0 (you have 0.1) updates=1 listed=1 removed=0',
            'No Version: before=0 key=Pub.Q version=Unknown source=novaos installed=0 old=0 button=3 '
            'line=Installed  -  n updates=0 listed=0 removed=0'])

    def test_requires(self):
        catalog = copy.deepcopy(self.catalog)
        runtime = copy.deepcopy(catalog['apps'][1])
        runtime.update(name='Runtime A', file='a.zip', exe='\\Windows\\System32\\a.dll', category='runtimes')
        second = copy.deepcopy(runtime)
        second.update(name='Runtime B', file='b.zip', exe='\\Windows\\System32\\b.dll', requires=['runtime a'])
        catalog['apps'][1]['requires'] = ['Runtime B', 'Runtime A']
        catalog['apps'] += [runtime, second]
        # what is needed comes first, each after what it needs, once; 7-Zip ahead for archives
        self.assertEqual(self.run_requires(catalog), {'7-Zip': '', 'Example Archive': ' 7-Zip,Runtime A,Runtime B',
                                                      'Runtime A': ' 7-Zip', 'Runtime B': ' 7-Zip,Runtime A'})
        self.assertEqual(self.run_catalog(catalog)[0], '4')
        for change in [['Nothing'], ['Example Archive'], ['Runtime A', 'runtime a'], [1], 'Runtime A',
                       ['Runtime A'] * 5, ['A', 'B', 'C', 'D', 'E']]:
            with self.subTest(requires=change):
                bad = copy.deepcopy(catalog)
                bad['apps'][1]['requires'] = change
                self.run_catalog(bad, False)
        bad = copy.deepcopy(catalog)                     # a loop: A needs B, which needs A
        bad['apps'][2]['requires'] = ['Runtime B']
        self.run_catalog(bad, False)
        bad = copy.deepcopy(catalog)                     # what is required must name its installed file
        bad['apps'][2]['exe'] = None
        self.run_catalog(bad, False)
        bundled = self.run_requires(self.bundled)
        self.assertEqual(bundled['OpenTyrian'], ' 7-Zip,Mesa 3D,DXVK')
        self.assertEqual(bundled['Godot Engine'], ' 7-Zip,Mesa 3D,DXVK,VKD3D-Proton')
        self.assertEqual(bundled['PowerShell 7'], ' 7-Zip,.NET Runtime 8,.NET Desktop Runtime 8')

    def run_badges(self, badges, valid=True):
        p = self.work / 'badges.json'
        p.write_bytes(badges if isinstance(badges, bytes) else json.dumps(badges).encode())
        r = subprocess.run([str(self.binary), str(p), 'badges'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0 if valid else 1, r.stderr)
        return r.stdout.splitlines()

    def test_nightly_badges(self):
        badges = {'schema_version': 1, 'date': '2026-10-14', 'commit': '549c6c7', 'run': 'https://example.org/1',
                  'apps': [{'name': 'Krita', 'result': 'passed', 'rating': 'Silver', 'tests': 1},
                           {'name': 'VLC media player', 'result': 'failed', 'rating': None}]}
        self.assertEqual(self.run_badges(badges), ['2 2026-10-14 549c6c7', 'Krita|0|Silver', 'VLC media player|1|'])
        self.run_badges(dict(badges, apps=[]))
        for change in [{'schema_version': 2}, {'date': ''}, {'commit': None},
                       {'apps': [{'name': 'Krita', 'result': 'maybe'}]},
                       {'apps': [{'name': 'Krita', 'result': 'passed', 'rating': 'Excellent'}]},
                       {'apps': [{'name': 'Krita'}]},
                       {'apps': [{'name': 'Krita', 'result': 'passed'}, {'name': 'krita', 'result': 'failed'}]}]:
            with self.subTest(change=change):
                self.run_badges(dict(badges, **change), False)
        missing = dict(badges); del missing['date']
        self.run_badges(missing, False)
        self.run_badges(b' ' * (64 * 1024 + 1), False)

    def test_badge_pictures(self):
        badges = {'schema_version': 1, 'date': '2026-12-07', 'commit': '6f88eec',
                  'apps': [{'name': 'Krita', 'result': 'passed', 'rating': 'Silver',
                            'icon': 'icons/krita.0a1b2c3d4e.png', 'screenshot': 'screenshots/krita.0a1b2c3d4e.png'},
                           {'name': 'PuTTY', 'result': 'passed', 'rating': None, 'icon': None,
                            'screenshot': 'screenshots/putty.ffffffffff.png'}]}
        self.assertEqual(self.run_badges(badges), [
            '2 2026-12-07 6f88eec', 'Krita|0|Silver|icons/krita.0a1b2c3d4e.png|screenshots/krita.0a1b2c3d4e.png',
            'PuTTY|0|||screenshots/putty.ffffffffff.png'])
        # a path must stay in its folder and make a plain file name
        for bad in [{'icon': 'screenshots/krita.png'}, {'icon': 'icons/../badges.png'}, {'icon': 'icons/Krita.png'},
                    {'screenshot': 'screenshots/a/b.png'}, {'icon': 'icons/krita.jpg'}, {'icon': 'krita.png'},
                    {'icon': 'icons/.png'}, {'icon': 7}]:
            with self.subTest(bad=bad):
                app = dict(badges['apps'][0], **bad)
                self.run_badges(dict(badges, apps=[app]), False)

    def schema2(self):
        """The repository's catalog as the nightly run publishes it, OpenTyrian tested"""
        sys.path.insert(0, str(ROOT / 'tools' / 'ci'))
        import build_catalog
        badges = {'schema_version': 1, 'date': '2026-12-16', 'commit': 'abc1234', 'run': 'r',
                  'apps': [{'name': 'OpenTyrian', 'result': 'passed', 'rating': 'Gold',
                            'icon': 'icons/opentyrian.1a2b.png', 'screenshot': 'screenshots/opentyrian.3c4d.png'}]}
        doc = build_catalog.schema2(self.bundled, [], badges, {})
        for e in doc['apps']:
            if e['name'] == 'OpenTyrian':
                e.update(works='Plays the first level', problems='No sound yet')
        return doc

    def test_schema_2(self):
        doc = self.schema2()
        self.assertEqual(self.run_catalog(doc)[0], str(len(doc['apps'])))
        # schema 1 skips the nightly fields; schema 2 reads and checks them
        one = copy.deepcopy(self.catalog)
        one['apps'][0].update(rating='Excellent', hidden='yes', screenshots=7)
        self.run_catalog(one)
        two = copy.deepcopy(self.catalog)
        two.update(schema_version=2, date='2026-12-16', commit='abc1234', run='r')
        two['apps'][1].update(category='games', hidden=True, rating='Gold', result='failed', failed_nights=2,
                              tested='2026-12-14', icon=None, screenshots=['screenshots/a.png', 'screenshots/b.png'],
                              works='Opens', problems=None)
        self.run_catalog(two)
        for field, value in [('rating', 'Excellent'), ('result', 'maybe'), ('hidden', 'yes'), ('failed_nights', -1),
                             ('icon', 'screenshots/a.png'), ('icon', 'icons/../x.png'), ('screenshots', 'screenshots/a.png'),
                             ('screenshots', ['icons/a.png']), ('screenshots', [7]), ('works', ''), ('works', 'a\nb'),
                             ('tested', ''), ('category', 'unknown')]:
            with self.subTest(field=field, value=value):
                bad = copy.deepcopy(two)
                bad['apps'][1][field] = value
                self.run_catalog(bad, False)
        bad = copy.deepcopy(two); bad['apps'][1]['category'] = 'games'
        one = copy.deepcopy(self.catalog); one['apps'][1]['category'] = 'games'
        self.run_catalog(one, False)          # schema 1 keeps "games" in store_category
        # schema 2 holds 1024 programs in 2 MiB; schema 1 keeps to 256 and 512 KiB
        many = copy.deepcopy(two)
        many['apps'] = []
        for i in range(1025):
            app = copy.deepcopy(self.catalog['apps'][0])
            app.update(name=f'App {i}', file=f'app{i}.exe')
            many['apps'].append(app)
        self.run_catalog(many, False)
        many['apps'].pop()
        self.assertEqual(self.run_catalog(many)[0], '1024')
        pad = copy.deepcopy(self.catalog)
        pad['padding'] = 'x' * (600 * 1024)
        self.run_catalog(pad, False)
        pad['schema_version'] = 2
        self.run_catalog(pad)
        self.run_catalog(b' ' * (2048 * 1024 + 1), False)

    def test_refresh_failure_atomic_save_busy_and_offline_fallback(self):
        p = self.work / 'catalog-2.json'
        p.write_text(json.dumps(self.schema2()))
        subprocess.run([str(self.binary), str(ROOT / 'userland/store/catalog.json'), 'integration', str(p)], check=True)


if __name__ == '__main__':
    unittest.main()
