# ImageGlass 9.3 (Duong Dieu Phap's image viewer, 64-bit, Windows Forms on
# .NET 8 drawing with Direct2D) installed the way a user gets it: the App
# Store's portable zip, which carries its own .NET 8 (self-contained), unpacked
# into C:\Programs\ImageGlass; Get installs the WebView2 runtime first, which
# its quick setup on the first start and its settings show their pages in.  It opens
# a PNG made for the test (colour bands and shapes, copied into
# C:\Apps\data), and its window, the picture in its viewer, must match
# tests/reference/imageglass.png.  ImageGlass.exe hands its first start to
# igcmd.exe and ends (App(processes=True)).  Windowed.
import os, time

DOC = 'ImageGlass (Windows Forms on .NET 8 with Direct2D: shows a picture)'
IG = r'C:\Programs\ImageGlass'
SRC = r'C:\Programs\ImageGlassTest'
DATA = r'C:\Apps\data'


def unpack(app, files, programs):
    """The picture in C:\\Programs\\ImageGlassTest"""
    from PIL import Image, ImageDraw
    d = os.path.join(programs, 'ImageGlassTest')
    os.makedirs(d, exist_ok=True)
    im = Image.new('RGB', (640, 400), (255, 255, 255))
    dr = ImageDraw.Draw(im)
    for i, c in enumerate([(220, 40, 40), (240, 160, 30), (240, 220, 40), (50, 170, 70),
                           (40, 110, 210), (120, 60, 180)]):
        dr.rectangle([0, i * 40, 639, i * 40 + 39], fill=c)
    dr.ellipse([60, 250, 220, 390], fill=(20, 20, 20))
    dr.rectangle([260, 260, 400, 390], fill=(0, 150, 160))
    dr.polygon([(450, 390), (520, 250), (590, 390)], fill=(200, 30, 120))
    im.save(os.path.join(d, 'picture.png'))


def shown(nova, echo):
    """.NET 8 starting; on its first start ImageGlass runs its quick setup
    (igcmd.exe, a WebView2 page), then its viewer decoding and drawing the
    picture"""
    time.sleep(90)
    show_screen(nova, 'imageglass-first-start.png')
    time.sleep(60)
    show_screen(nova, 'imageglass-later.png')
    # (for now: what the quick setup and WebView2 logged, until it starts)
    import re
    with open(nova.sr.path, 'rb') as f:
        text = f.read().decode('latin-1')
    for l in text.splitlines():
        if re.search(r'igcmd|ole32|WebView|msedge|webview|Ro[A-Z][a-z]+|class not', l):
            print('    seen: ' + l[:400], flush=True)
    return None


APP = App('ImageGlass', '9.3.2.520',
          'https://github.com/d2phap/ImageGlass/releases/download/9.3.2.520/ImageGlass_9.3.2.520_x64.zip',
          'ImageGlass', [Test('install from the App Store', 'store install ImageGlass', store='ImageGlass', timeout=1800),
                         Test('its files', rf'cmd.exe /c "dir /s /b {IG}\ImageGlass.exe"', [r'ImageGlass\.exe']),
                         Test('the picture', rf'cmd.exe /c "copy /y {SRC}\picture.png {DATA}"', [r'1 file\(s\) copied']),
                         # (for now: ImageGlass's own WebView2 loader, in a plain host, then elevated as ImageGlass runs)
                         Test('its WebView2 loader', rf'wv2host.exe {IG}\ImageGlass_9.3.2.520_x64\WebView2Loader.dll',
                              [r'wv2host: done'], timeout=600),
                         Test('its WebView2 loader, elevated', rf'wv2host.exe {IG}\ImageGlass_9.3.2.520_x64\WebView2Loader.dll',
                              [r'wv2host: done'], timeout=600, elevated=True),
                         Test('show the picture', rf'start {IG}\ImageGlass_9.3.2.520_x64\ImageGlass.exe {DATA}\picture.png',
                              timeout=120)],
          store='ImageGlass', gui=True, processes=True, runtimes=['WebView2 Runtime'], unpack=unpack, interact=shown)
