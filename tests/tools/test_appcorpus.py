"""Host-side corpus assertion/reporting regressions; no VM or downloads required."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
import appcorpus
from selftest import verdict


class CorpusTests(unittest.TestCase):
    def test_report_separates_outcomes_and_includes_missing_results(self):
        apps = [SimpleNamespace(name=n, version='1') for n in ('pass', 'fail', 'skip', 'blocked', 'missing')]
        results = {'pass': (None, 1, [('test', None)]), 'fail': ('kernel panic', 1, [('test', 'kernel panic')]),
                   'skip': ('skipped: no audio', 0, []), 'blocked': ('not run: kernel panic', 0, [])}
        with tempfile.TemporaryDirectory() as d:
            summary = Path(d) / 'summary.md'
            with contextlib.redirect_stdout(io.StringIO()) as out:
                appcorpus.report(SimpleNamespace(summary=str(summary), out=d), apps, results)
            self.assertIn('1 passed, 1 failed, 1 skipped, 2 not run (5 programs selected)', out.getvalue())
            text = summary.read_text()
            self.assertIn('| missing | 1 | ⏭ not run: no result recorded', text)
            self.assertIn('| fail | 1 | ❌ kernel panic', text)
            report = json.loads((Path(d) / 'results.json').read_text())
            self.assertEqual(report['counts'], {'passed': 1, 'failed': 1, 'skipped': 1, 'not run': 2})
            self.assertEqual([p['outcome'] for p in report['programs']],
                             ['passed', 'failed', 'skipped', 'not run', 'not run'])

    def test_diff_map_shows_where_a_screenshot_differs(self):
        from PIL import Image, ImageDraw
        with tempfile.TemporaryDirectory() as d:
            ref, shot = Path(d) / 'ref.png', Path(d) / 'shot.png'
            Image.new('RGB', (1280, 800), (20, 40, 60)).save(ref)
            im = Image.new('RGB', (1280, 800), (20, 40, 60))
            ImageDraw.Draw(im).rectangle((0, 760, 1279, 799), fill=(250, 250, 250))   # a changed bottom strip
            im.save(shot)
            box, lines = appcorpus.diff_map(str(shot), str(ref))
            self.assertEqual(box, (0, 760, 1280, 800))
            self.assertEqual(len(lines), 20)
            self.assertEqual(lines[-1], '#' * 32)
            self.assertTrue(all(line == '.' * 32 for line in lines[:19]))
            self.assertEqual(appcorpus.diff_map(str(ref), str(ref)), (None, ['.' * 32] * 20))
            import base64, io
            back = Image.open(io.BytesIO(base64.b64decode(appcorpus.reference_png(str(shot)))))
            self.assertEqual(back.size, (1280, 800))
            self.assertEqual(back.convert('RGB').getpixel((10, 790)), (250, 250, 250))
            self.assertEqual(back.convert('RGB').getpixel((10, 10)), (20, 40, 60))

    def test_runtimes_novaos_builds_come_from_local_downloads(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as d:
            local, work = Path(d) / 'local', Path(d) / 'work'
            local.mkdir()
            (local / 'vkd3d-proton.7z').write_bytes(b'local build')
            fetched = []
            fake_fetch = lambda url, cache: fetched.append(url) or str(Path(d) / 'fetched')
            (Path(d) / 'fetched').write_bytes(b'download')
            app = SimpleNamespace(runtimes=['VKD3D-Proton', 'DXVK'])
            with mock.patch.dict('os.environ', {'CORPUS_LOCAL_DOWNLOADS': str(local)}), \
                 mock.patch.object(appcorpus, 'fetch', fake_fetch), mock.patch.object(appcorpus, 'stage_7zip'):
                appcorpus.stage_runtimes(app, None, str(work))
            self.assertEqual((work / 'Downloads' / 'vkd3d-proton.7z').read_bytes(), b'local build')
            self.assertEqual(fetched, [appcorpus.catalog_entry('DXVK')[0], appcorpus.SEVENZIP])

    def test_isolated_apps_declare_network_without_inheriting_other_apps(self):
        for name in ('WebView2', 'Firefox', 'PuTTY'):
            with self.subTest(app=name):
                app = next(a for a in appcorpus.APPS if a.name == name)
                self.assertTrue(appcorpus.network_required([app]))
        webview = next(a for a in appcorpus.APPS if a.name == 'WebView2')
        self.assertFalse(webview.net)  # no unrelated echo server
        self.assertFalse(webview.https)
        self.assertFalse(appcorpus.network_required([next(a for a in appcorpus.APPS if a.name == 'jq')]))

    def test_failure_lines_keep_a_repeated_line_once(self):
        out = 'start\n[SCHED] tick\nretry\nother\nretry\nretry\nend'
        self.assertEqual(appcorpus.failure_lines(out), ['start', 'retry  (x3)', 'other', 'end'])

    def test_process_lines_keep_starts_command_lines_and_ends(self):
        out = ('[UM] Started BugReporter.exe (PID 7): 9 module(s), entry 0x1, 64 KB\n'
               '[UM]   command line: "BugReporter.exe" ' + 'x' * 3000 + '\n'
               '[UM]     coreclr.dll+0x10  (x2)\n[WM]   #8 "Error" z 41\n'
               '[UM] BugReporter.exe (PID 7) exited with code 0\n')
        lines = appcorpus.process_lines(out)
        self.assertEqual(len(lines), 3)
        self.assertTrue(lines[1].startswith('[UM]   command line: "BugReporter.exe" x'))
        self.assertEqual(len(lines[1]), 1500)
        self.assertIn('(PID 7) exited', lines[2])

    def test_crash_lines_keep_the_crash_and_its_stack(self):
        out = ('[UM] Started a.exe (PID 7): 9 module(s)\n'
               '[UM] a.exe (PID 7) crashed: fail fast, code 7, at m.dll+0x24c639\n'
               '[UM]   stack +0008: m.dll+0x1234\n[UM]   stack +0010: a.exe+0x99\n'
               '[WM] Windows, topmost first:\n[UM]   stack +0018: other.dll+0x1\n')
        self.assertEqual(appcorpus.crash_lines(out), [
            '[UM] a.exe (PID 7) crashed: fail fast, code 7, at m.dll+0x24c639',
            '[UM]   stack +0008: m.dll+0x1234', '[UM]   stack +0010: a.exe+0x99'])

    def test_log_text_keeps_the_file_alone(self):
        cmd = r'cmd.exe /c type "C:\P\crash.log"'
        out = ('C:\\Documents> ' + cmd + '\r\n[UM] Started cmd.exe (PID 9): 4 module(s)\r\n'
               '[SCHED] Created thread \'cmd.exe:9\' TID=3\r\nException: System.InvalidCastException\r\n   at A.B()\r\n\r\nC:\\Documents>\r\n')
        self.assertEqual(appcorpus.log_text(out, cmd), 'Exception: System.InvalidCastException\n   at A.B()')

    def test_webview_requires_install_success(self):
        app = next(a for a in appcorpus.APPS if a.name == 'WebView2')
        self.assertEqual(app.tests[0].store, 'WebView2 Runtime')

    def test_webview_requires_every_host_milestone(self):
        t = next(a for a in appcorpus.APPS if a.name == 'WebView2').tests[1]
        prefix = '[UM] Started cmd.exe (PID 1)\n'
        suffix = '[UM] cmd.exe (PID 1) exited with code 0\n'
        lines = ['wv2host: runtime 1.2.3', 'wv2host: environment',
                 'wv2host: controller (browser process 2)', 'wv2host: navigation ok',
                 'wv2host: script "NovaOS WebView2 / 42"', 'wv2host: done']
        def check(items):
            return verdict(t, prefix + '\n'.join(items) + '\n' + suffix, True, 'cmd.exe')
        self.assertIsNone(check(lines))
        for i in range(len(lines)):
            with self.subTest(missing=lines[i]):
                self.assertIsNotNone(check(lines[:i] + lines[i + 1:]))
        self.assertIsNotNone(check(['wv2host: no runtime found (80070002)']))
        self.assertIsNotNone(check(lines[:2]))
        self.assertIsNotNone(check(lines[:-2] + ['wv2host: script "wrong / 42"', lines[-1]]))

    def test_pop3_mailbox_serves_hello_eml_and_counts_downloads(self):
        import poplib
        server = appcorpus.Pop3Server()
        try:
            box = poplib.POP3('127.0.0.1', appcorpus.POP3_PORT, timeout=10)
            with self.assertRaises(poplib.error_proto):
                box.stat()                                  # (not signed in)
            box.user(appcorpus.SSH_USER)
            box.pass_(appcorpus.SSH_PASSWORD)
            self.assertEqual(box.stat(), (1, len(appcorpus.hello_eml())))
            self.assertEqual(server.retrieved, 0)
            lines = box.retr(1)[1]
            self.assertEqual(b'\r\n'.join(lines) + b'\r\n', appcorpus.hello_eml())
            box.dele(1)
            box.quit()
            self.assertEqual((server.retrieved, server.signins), (1, 1))
        finally:
            server.close()


if __name__ == '__main__':
    unittest.main()
