# PeaZip 11.0 (Giorgio Tani's archive manager, 64-bit, written in Free Pascal
# with Lazarus's LCL on Win32) installed the way a user gets it: the App
# Store's portable zip, unpacked into C:\Programs\PeaZip.  Its bundled 7-Zip
# console program first tests a zip made for the test, then PeaZip opens the
# zip in its browser (it lists the archive by running 7z.exe and reading its
# output through a pipe), and its window must match
# tests/reference/peazip.png, its toolbar and sidebar icons drawn with their
# transparency (the LCL makes them with CreateBitmap), and its menu bar's
# names apart and whole (the LCL draws them itself, as owner-drawn items,
# in the width it measures and the two average characters Windows adds).
# Windowed.
import os, time, zipfile

DOC = 'PeaZip (Free Pascal and Lazarus: opens an archive)'
PZ = r'C:\Programs\PeaZip\peazip_portable-11.0.0.WIN64'
SRC = r'C:\Programs\PeaZipTest'
DATA = r'C:\Apps\data'


def unpack(app, files, programs):
    """The zip in C:\\Programs\\PeaZipTest: three files, fixed dates"""
    d = os.path.join(programs, 'PeaZipTest')
    os.makedirs(d, exist_ok=True)
    with zipfile.ZipFile(os.path.join(d, 'sample.zip'), 'w', zipfile.ZIP_DEFLATED) as z:
        for name, text in [('readme.txt', 'An archive opened by PeaZip on NovaOS.\r\n' * 20),
                           ('notes/todo.txt', 'Test the archive.\r\nOpen it in PeaZip.\r\n'),
                           ('data.csv', 'a,b,c\r\n' + ''.join(f'{i},{i * i},{i * i * i}\r\n' for i in range(200)))]:
            z.writestr(zipfile.ZipInfo(name, (2026, 12, 30, 12, 0, 0)), text, zipfile.ZIP_DEFLATED)


def opened(nova, echo):
    """PeaZip lists the archive through 7z.exe"""
    time.sleep(45)
    return None


APP = App('PeaZip', '11.0.0',
          'https://github.com/peazip/PeaZip/releases/download/11.0.0/peazip_portable-11.0.0.WIN64.zip',
          'PeaZip', [Test('install from the App Store', 'store install PeaZip', store='PeaZip', timeout=1200),
                     Test('its files', rf'cmd.exe /c "dir /b {PZ}"', [r'peazip\.exe', r'pea\.exe']),
                     Test('the zip', rf'cmd.exe /c "copy /y {SRC}\sample.zip {DATA}"', [r'1 file\(s\) copied']),
                     Test('its 7-Zip tests the zip', rf'{PZ}\res\bin\7z\7z.exe t {DATA}\sample.zip',
                          [r'Files: 3', r'Everything is Ok'], timeout=120),
                     Test('open the zip', rf'start {PZ}\peazip.exe {DATA}\sample.zip', timeout=120)],
          store='PeaZip', gui=True, unpack=unpack, interact=opened)
