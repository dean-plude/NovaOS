# Greenshot 1.2.10 (screenshot tool, a .NET Framework 4 program: Windows
# Forms) installed the way a user gets it: one Get in the App Store, which
# installs what its listing requires first, Wine Mono, then Greenshot's
# portable zip into C:\Programs\Greenshot.  NovaOS's mscoree.dll starts it
# on Wine Mono, and it sits in the notification area with Print Screen
# registered as its hot key (RegisterHotKey).  Its first start asks for a
# language (Enter: English).  Print Screen opens its region capture over
# the frozen screen (its magnifier follows the pointer), a rectangle is
# dragged there, and from the menu of what to do with the capture "Save
# directly" saves it as a PNG on the desktop (C:\Desktop, its default
# folder).  A second region capture leaves that menu up for the screenshot,
# which must match tests/reference/greenshot.png; a click on its Close
# closes it, and Greenshot, still in the notification area, is stopped.
# Windowed, takes the keyboard.
import time

DOC = 'Greenshot (a .NET Framework program on Wine Mono: captures a region of the screen)'
GREENSHOT = r'C:\Programs\Greenshot'


def capture(nova, echo):
    """Its first start (English), then two region captures: the first saved
    from its menu, the second's menu left up"""
    time.sleep(90)
    nova.keys('ret')                    # (English, in its language chooser)
    time.sleep(30)
    for save in (True, False):
        nova.move_to(300, 200)          # (where the region starts)
        nova.keys('print')
        time.sleep(30)
        nova.drag(300, 200, 700, 500)
        time.sleep(30)
        if save:
            nova.click(800, 414)        # its menu's "Save directly (using preferred file output settings)"
            time.sleep(30)
    return None


APP = App('Greenshot', '1.2.10.6',
          'https://github.com/greenshot/greenshot/releases/download/Greenshot-RELEASE-1.2.10.6/'
          'Greenshot-NO-INSTALLER-1.2.10.6-RELEASE.zip',
          'Greenshot', [Test('install from the App Store', 'store install Greenshot', store='Greenshot', timeout=1800),
                        Test('capture a region', rf'start {GREENSHOT}\Greenshot.exe', timeout=300),
                        Test('saved capture', r'cmd.exe /c "dir /b C:\Desktop"', [r'\d{4}-\d{2}-\d{2} [^\r\n]*\.png'])],
          store='Greenshot', gui=True, runtimes=['Wine Mono'], interact=capture,
          closes=[lambda nova: nova.click(717, 708)], close_wait=30)   # (the menu's Close)
