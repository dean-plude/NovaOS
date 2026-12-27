# ShareX 19.0.1 (screen capture, 64-bit, Windows Forms on .NET 9) installed
# the way a user gets it: the App Store's portable zip, which carries its
# own .NET 9 (self-contained: no runtime from the Store), unpacked into
# C:\Programs\ShareX.  ShareX registers Print Screen as a hot key
# (RegisterHotKey); once its main window is up the test presses Print
# Screen, and ShareX captures the whole screen and saves the picture as a
# PNG under its portable folder (C:\Programs\ShareX\ShareX\Screenshots\
# YYYY-MM); then Ctrl+Print opens its region capture over the screen and a
# rectangle dragged there is saved too (ShareX_*.png).  The main window,
# its list showing both captures, must match tests/reference/sharex.png.
# Alt+F4 sends ShareX to the tray, so it is stopped when the test moves on,
# and both PNGs must be there.  ShareX's
# default upload of a capture fails: the corpus VM has no network.
# Windowed, takes the keyboard.
import time


def print_screen(nova, echo):
    """Print Screen, ShareX's hot key for a capture of the whole screen; then
    Ctrl+Print, its region capture, and a rectangle dragged over the screen"""
    nova.keys('print')
    time.sleep(60)                      # the capture, saved and listed
    nova.keys('ctrl-print')
    time.sleep(30)                      # (its region capture window over the screen)
    nova.keys('ctrl-alt-f12')           # TEMP look: every window, into the log
    time.sleep(10)
    with open(nova.sr.path, errors='replace') as f:
        log = f.read()
    print('    TEMP ' + '\n    TEMP '.join([l for l in log.splitlines() if l.startswith('[WM]') or 'ShareX' in l][-60:]), flush=True)
    show_screen(nova, 'sharex-region')
    nova.drag(300, 200, 700, 500)
    time.sleep(60)                      # the region, saved and listed
    return 'TEMP: fails on purpose (region capture window look)'


DOC = 'ShareX (Windows Forms on .NET 9: captures the screen to a PNG)'
SHAREX = r'C:\Programs\ShareX'

APP = App('ShareX', '19.0.1',
          'https://github.com/ShareX/ShareX/releases/download/v19.0.1/ShareX-19.0.1-portable.zip',
          'ShareX', [Test('install from the App Store', 'store install ShareX', store='ShareX', timeout=1200),
                     Test('capture the screen', rf'start {SHAREX}\ShareX.exe', timeout=420),
                     Test('saved capture', rf'cmd.exe /c "dir /s /b {SHAREX}\ShareX\Screenshots"',
                          [r'Screenshots\\\d{4}-\d{2}\\(?!ShareX_)[^\\\r\n]+\.png',
                           r'Screenshots\\\d{4}-\d{2}\\ShareX_[^\\\r\n]+\.png'])],
          store='ShareX', gui=True, interact=print_screen)
