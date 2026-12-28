# KeePass 2.62 (Dominik Reichl's password manager, a .NET Framework 4
# program: Windows Forms) installed the way a user gets it: one Get in the
# App Store, which installs what its listing requires first, Wine Mono
# (its Windows Installer package), then KeePass's portable zip into
# C:\Programs\KeePass.  NovaOS's mscoree.dll starts it on Wine Mono.  It
# then opens the password database KeePassXC's test opens too (passwords.kdbx,
# KDBX 4 with Argon2d, master password "novaos" given on its command line),
# copied with a settings file into C:\Apps\data: the settings answer its
# first-run question about checking for updates (no).  Its main window
# shows the database's groups and entries, which must match
# tests/reference/keepass.png.  Windowed.
import base64, os, time

DOC = 'KeePass 2 (a .NET Framework program on Wine Mono: opens a password database)'
KEEPASS = r'C:\Programs\KeePass'
SRC = r'C:\Programs\KeePassTest'
DATA = r'C:\Apps\data'

# The same database as KeePassXC's test (tests/appcorpus/870-keepassxc.py):
# groups Root and NovaOS, entries Router (in Root), GitHub and Email (in NovaOS)
DATABASE = (
    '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'
)

# KeePass's own settings file: no update check, and no question about it
CONFIG = ('<?xml version="1.0" encoding="utf-8"?>\n'
          '<Configuration xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" '
          'xmlns:xsd="http://www.w3.org/2001/XMLSchema">\n'
          '\t<Application>\n\t\t<Start>\n'
          '\t\t\t<CheckForUpdate>false</CheckForUpdate>\n'
          '\t\t\t<CheckForUpdateConfigured>true</CheckForUpdateConfigured>\n'
          '\t\t</Start>\n\t</Application>\n</Configuration>\n')


def unpack(app, files, programs):
    """The database and the settings in C:\\Programs\\KeePassTest"""
    d = os.path.join(programs, 'KeePassTest')
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, 'passwords.kdbx'), 'wb') as f:
        f.write(base64.b64decode(''.join(DATABASE)))
    with open(os.path.join(d, 'KeePass.config.xml'), 'w', newline='\r\n') as f:
        f.write(CONFIG)


def opened(nova, echo):
    """Deriving the key (Argon2d, 64 MiB, in managed code) takes a while"""
    time.sleep(150)
    return None


APP = App('KeePass', '2.62', 'https://sourceforge.net/projects/keepass/files/KeePass%202.x/2.62/KeePass-2.62.zip/download',
          'KeePass', [Test('install from the App Store', 'store install KeePass', store='KeePass', timeout=1800),
                      Test('its files', rf'cmd.exe /c "dir /b {KEEPASS}"', [r'KeePass\.exe', r'KeePass\.XmlSerializers\.dll']),
                      Test('the database and settings', rf'cmd.exe /c "copy /y {SRC}\* {DATA}"', [r'2 file\(s\) copied']),
                      Test('open the database', rf'start {KEEPASS}\KeePass.exe {DATA}\passwords.kdbx -pw:novaos '
                           rf'-cfg-local:{DATA}\KeePass.config.xml', timeout=120)],
          store='KeePass', gui=True, runtimes=['Wine Mono'], unpack=unpack, interact=opened)
