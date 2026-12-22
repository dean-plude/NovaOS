# qBittorrent 5.0.2 (BitTorrent client, 64-bit, Qt 6) installed the way a
# user gets it: the App Store's download (its NSIS installer, put in
# C:\Downloads) run silently, as the Store's Install would run it with its
# defaults, into C:\Programs\qBittorrent.  qBittorrent then opens
# C:\Apps\data\corpus.torrent (a one-file torrent the corpus makes,
# announced to the corpus's tracker on the host).  Its first start shows
# the Legal Notice, which Enter accepts (OK); then the Add torrent dialog
# comes up over the main window, and Enter adds the torrent.  qBittorrent
# asks the tracker for peers and downloads the file from the corpus's
# seeder on the host (tools/appcorpus.py's BtSeeder, 10.0.2.2 on QEMU's
# user network), which must have sent all of it; the main window, the
# torrent listed as done, must match tests/reference/qbittorrent.png.
# Alt+F4 closes qBittorrent, and the downloaded file must hold the
# torrent's text.  Its profile is C:\Downloads\qbt (--profile; one
# beside qbittorrent.exe would be under C:\Programs, which a user cannot
# write to), with settings that keep it to plain TCP (the seeder speaks no
# uTP or encryption), save into C:\Downloads\bt and turn off its check for
# a newer version (whose Yes/No question would take the Alt+F4).
# Windowed, takes the keyboard.
import os, time

SETUP = r'C:\Downloads\qbittorrent_5.0.2_x64_setup.exe'
QBT = r'C:\Programs\qBittorrent\qbittorrent.exe'
SETTINGS = '''[BitTorrent]
Session\\BTProtocol=TCP
Session\\Encryption=2
Session\\DefaultSavePath=C:/Downloads/bt
Session\\DHTEnabled=false
Session\\LSDEnabled=false
Session\\PeXEnabled=false

[Preferences]
General\\ExitConfirm=false
Advanced\\updateCheck=false
'''


def profile(app, files, programs):
    """qBittorrent's profile in C:\\Downloads\\qbt (beside the Programs
    folder the Store's download goes to), with its settings in
    <profile>\\qBittorrent\\config"""
    path = os.path.join(os.path.dirname(programs), 'Downloads', 'qbt', 'qBittorrent', 'config')
    os.makedirs(path, exist_ok=True)
    with open(os.path.join(path, 'qBittorrent.ini'), 'w', newline='\r\n') as f:
        f.write(SETTINGS)


def download(nova, echo):
    """OK on the first start's Legal Notice, OK on the Add torrent dialog,
    then the download from the seeder"""
    nova.keys('ret')
    time.sleep(90)
    nova.keys('ret')
    for _ in range(90):
        if bt_uploaded() >= len(SAMPLE):
            break
        time.sleep(2)
    time.sleep(15)                      # (the torrent listed as done)
    if bt_uploaded() < len(SAMPLE):
        return f'the seeder sent {bt_uploaded()} of {len(SAMPLE)} bytes'
    return None


DOC = 'qBittorrent (a Qt 6 program: downloads a torrent from a peer)'

APP = App('qBittorrent', '5.0.2',
          'https://sourceforge.net/projects/qbittorrent/files/qbittorrent-win32/qbittorrent-5.0.2/qbittorrent_5.0.2_x64_setup.exe/download',
          'qBittorrent', [Test('install', rf'{SETUP} /S', timeout=600),
                          Test('download a torrent', rf'start {QBT} --profile=C:\Downloads\qbt {A}\data\corpus.torrent',
                               timeout=240),
                          Test('the downloaded file', r'findstr.exe /c:"needle" C:\Downloads\bt\hello.txt',
                               [r'a needle in a haystack'])],
          unpack=profile, store='qBittorrent', gui=True, interact=download, bt=True)
