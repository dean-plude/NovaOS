# Greenshot 1.2.10 (screenshot tool, a .NET Framework 4 program: Windows
# Forms) installed the way a user gets it: one Get in the App Store, which
# installs what its listing requires first, Wine Mono, then Greenshot's
# portable zip into C:\Programs\Greenshot.  NovaOS's mscoree.dll starts it
# on Wine Mono, and it sits in the notification area with Print Screen
# registered as its hot key (RegisterHotKey).  Its first start asks for a
# language (Enter: English).  Print Screen opens its region capture over
# the frozen screen, a rectangle is dragged there, and from the menu of
# what to do with the capture "Save directly" saves it as a PNG on the
# desktop (C:\Desktop, its default folder).  Windowed, takes the keyboard.
import time

DOC = 'Greenshot (a .NET Framework program on Wine Mono: captures a region of the screen)'
GREENSHOT = r'C:\Programs\Greenshot'


def capture(nova, echo):
    """Its first start, then Print Screen and a rectangle (the steps shown
    in the log while the test is being worked out)"""
    time.sleep(90)
    show_screen(nova, 'greenshot-started.png')
    nova.keys('ret')
    time.sleep(30)
    show_screen(nova, 'greenshot-after-enter.png')
    nova.move_to(300, 200)              # (where the region will start)
    nova.keys('print')
    time.sleep(30)
    show_screen(nova, 'greenshot-print.png')
    nova.drag(300, 200, 700, 500)
    time.sleep(30)
    show_screen(nova, 'greenshot-dragged.png')
    nova.keys('ctrl-alt-f12')           # (its windows, on the serial log)
    time.sleep(5)
    nova.click(800, 414)                # its menu's "Save directly (using preferred file output settings)"
    time.sleep(30)
    return None


APP = App('Greenshot', '1.2.10.6',
          'https://github.com/greenshot/greenshot/releases/download/Greenshot-RELEASE-1.2.10.6/'
          'Greenshot-NO-INSTALLER-1.2.10.6-RELEASE.zip',
          'Greenshot', [Test('install from the App Store', 'store install Greenshot', store='Greenshot', timeout=1800),
                        Test('capture a region', rf'start {GREENSHOT}\Greenshot.exe', timeout=300),
                        Test('saved capture', r'cmd.exe /c "dir /b C:\Desktop"', [r'\d{4}-\d{2}-\d{2} [^\r\n]*\.png'])],
          store='Greenshot', gui=True, runtimes=['Wine Mono'], interact=capture)
