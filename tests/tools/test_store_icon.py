"""tools/ci/store_icon.py: the corpus programs' icons for the App Store."""
import io
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'ci'))
import store_icon  # noqa: E402


class T:
    def __init__(self, cmd):
        self.cmd = cmd


class App:
    def __init__(self, name, url, tests, store=None):
        self.name, self.url, self.tests, self.store = name, url, tests, store


class StoreIconTests(unittest.TestCase):
    def test_program_names_skip_installers_and_helpers(self):
        app = App('GIMP', 'https://example.org/gimp-2.10.38-setup.exe/download',
                  [T(r'C:\Downloads\gimp-2.10.38-setup.exe /VERYSILENT'), T('cmd /c spooltest.exe'),
                   T(r'"C:\Programs\GIMP 2\bin\gimp-2.10.exe" --new-instance')], store='GIMP')
        catalog = {'apps': [{'name': 'GIMP', 'url': app.url, 'exe': 'GIMP 2\\bin\\gimp-2.10.exe'}]}
        self.assertEqual(store_icon.exe_names(app, catalog), ['gimp-2.10.exe'])
        self.assertEqual(store_icon.exe_names(App('X', 'https://e.org/x.zip', [T('x.exe'), T('cmd /c y.exe'), T('x.exe -h')])),
                         ['x.exe', 'y.exe'])

    def test_exe_found_in_a_zip_and_icon_written(self):
        from PIL import Image
        with tempfile.TemporaryDirectory() as tmp:
            archive = Path(tmp) / 'app.zip'
            with zipfile.ZipFile(archive, 'w') as z:
                z.writestr('App-1.0/readme.txt', 'hi')
                z.writestr('App-1.0/bin/App.exe', b'MZ program')
            self.assertEqual(store_icon.find_exe(str(archive), ['app.exe'], tmp), b'MZ program')
            self.assertIsNone(store_icon.find_exe(str(archive), ['other.exe'], tmp))
            self.assertIsNone(store_icon.icon_from_pe(b'MZ program'))
            ico = io.BytesIO()
            Image.new('RGBA', (48, 48), (0, 128, 0, 255)).save(ico, 'ICO', sizes=[(16, 16), (48, 48)])
            out = Path(tmp) / 'icons' / 'app.png'
            self.assertTrue(store_icon.icon_png(ico.getvalue(), out))
            with Image.open(out) as im:
                self.assertEqual(im.size, (store_icon.ICON, store_icon.ICON))
            self.assertFalse(store_icon.icon_png(b'not an icon', out))


if __name__ == '__main__':
    unittest.main()
