# WinSCP 6.3.5 (SFTP, FTP and SCP client; 32-bit, Delphi VCL) installed
# the way a user gets it: the App Store's download (its Inno Setup
# installer, put in C:\Downloads) run silently for all users, as the
# Store's Install would run it with its defaults, into C:\Programs\WinSCP.
# WinSCP then opens its Login dialog (the session's protocol, host, port
# and user fields) over its main window, whose two panels open on local
# folders (its drive tree starts from the shell's desktop folder); the screenshot must
# match tests/reference/winscp.png.  Alt+F4 closes the Login dialog, a
# second one WinSCP.  Windowed, takes the keyboard.  Then its console,
# WinSCP.com, signs in over SFTP to the SSH server tools/appcorpus.py runs
# on the host (password; -hostkey=* takes the key this run made), downloads
# hello.txt, whose line must arrive, and uploads it back as up.txt.
import re

SETUP = r'C:\Downloads\WinSCP-6.3.5-Setup.exe'
PROGRAM = r'C:\Programs\WinSCP'

DOC = 'WinSCP (a Delphi VCL program: its Login dialog)'

APP = App('WinSCP', '6.3.5',
          'https://sourceforge.net/projects/winscp/files/WinSCP/6.3.5/WinSCP-6.3.5-Setup.exe/download',
          'WinSCP', [Test('install', rf'{SETUP} /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- /ALLUSERS', timeout=600),
                     Test('its folder', rf'cd "{PROGRAM}"', builtin=True),
                     Test('Login dialog', 'start WinSCP.exe', timeout=120),
                     Test('back to Documents', r'cd C:\Documents', builtin=True),
                     Test('SFTP transfer', rf'{PROGRAM}\WinSCP.com /ini=nul /command '
                                           rf'"open sftp://{SSH_USER}:{SSH_PASSWORD}@10.0.2.2:{SSH_PORT}/ -hostkey=*" '
                                           r'"get hello.txt C:\Documents\hello.txt" "put C:\Documents\hello.txt up.txt" "exit"',
                          [r'hello\.txt', r'up\.txt'], timeout=300),
                     Test('the downloaded file', r'type C:\Documents\hello.txt', [re.escape(SSH_FILE)], builtin=True)],
          store='WinSCP', gui=True, closes=2, ssh=True)
