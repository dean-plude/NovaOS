# ImageGlass 9.3 (Duong Dieu Phap's image viewer, 64-bit, Windows Forms on
# .NET 9 drawing with Direct2D) installed the way a user gets it: the App
# Store's portable zip, which carries its own .NET 9 (self-contained), unpacked
# into C:\Programs\ImageGlass; Get installs the WebView2 runtime first, which
# its quick setup on the first start and its settings show their pages in.
# ImageGlass.exe hands its first start to igcmd.exe and ends
# (App(processes=True)); the test clicks "Skip this and launch ImageGlass" on
# the quick setup's page (a click in a WebView2 page), ImageGlass starts
# again and shows its welcome picture, and its window must match
# tests/reference/imageglass.png (its title's separators show as "|").
# Windowed.
import time

DOC = 'ImageGlass (Windows Forms on .NET 9 with Direct2D and WebView2: shows a picture)'
IG = r'C:\Programs\ImageGlass'


def shown(nova, echo):
    """.NET 9 starting; on its first start ImageGlass runs its quick setup
    (igcmd.exe, a WebView2 page): "Skip this and launch ImageGlass" ends it
    and starts ImageGlass again, which shows its welcome picture"""
    time.sleep(120)
    show_screen(nova, 'imageglass-quick-setup.png')
    nova.click(515, 631)                # Skip this and launch ImageGlass
    time.sleep(90)
    return None


APP = App('ImageGlass', '9.3.2.520',
          'https://github.com/d2phap/ImageGlass/releases/download/9.3.2.520/ImageGlass_9.3.2.520_x64.zip',
          'ImageGlass', [Test('install from the App Store', 'store install ImageGlass', store='ImageGlass', timeout=1800),
                         Test('its files', rf'cmd.exe /c "dir /s /b {IG}\ImageGlass.exe"', [r'ImageGlass\.exe']),
                         Test('start it', rf'start {IG}\ImageGlass_9.3.2.520_x64\ImageGlass.exe', timeout=120)],
          store='ImageGlass', gui=True, processes=True, runtimes=['WebView2 Runtime'], interact=shown)
