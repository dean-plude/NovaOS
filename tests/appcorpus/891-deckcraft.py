# DeckCraft, ArtCraft's open-source presentation program (Rust, egui on wgpu), installed
# from the App Store as PhotoCraft is (886-photocraft.py).  Its Windows build
# draws only with Direct3D 12, so the App Store's Mesa 3D, DXVK and
# VKD3D-Proton are installed first, as a user without a GPU driver would:
# NovaOS's d3d12.dll hands the device to VKD3D-Proton on lavapipe, and wgpu
# compiles its shaders with NovaOS's d3dcompiler_47 (shader model 5.1, its
# sampler heap).  Its window must show its user interface (not stay black,
# as it did while egui's vertex shader was miscompiled: hlsltest's const
# copies) within ten minutes without KVM; then it is maximized
# (it starts beside the Terminal), and the window must match
# tests/reference/deckcraft.png.  Windowed.
import os
import time

DOC = 'DeckCraft'
EXE = r'C:\Programs\DeckCraft\deckcraft-0.5.0-windows-x64-portable\deckcraft.exe'


def drawn(nova, echo):
    """The window (below its title bar, above the taskbar) stops being one flat
    colour (black) within ten minutes"""
    from PIL import Image, ImageStat
    f = os.path.join(nova.work, 'deckcraft-drawn.png')
    for _ in range(60):
        time.sleep(10)
        nova.shot(f)
        g = Image.open(f).convert('L')
        w, h = g.size
        if ImageStat.Stat(g.crop((w // 6, h // 8, w, 7 * h // 8))).stddev[0] > 12:
            maximize(nova)            # (then it covers the Terminal, for the screenshot)
            return None
    return 'its window stayed one flat colour for ten minutes (nothing drawn)'


def save(nova):
    """A new deck in the first theme, then Ctrl+S: the Save dialog, then its path"""
    nova.click(130, 238)                # (the DeckCraft theme)
    time.sleep(30)
    show_screen(nova, 'deckcraft-new')  # TEMP: where the slide's title is
    nova.click(640, 300)
    time.sleep(5)
    nova.qmp.type('Hello from NovaOS')
    time.sleep(10)
    show_screen(nova, 'deckcraft-typed')  # TEMP
    nova.keys('ctrl-s')
    time.sleep(60)
    show_screen(nova, 'deckcraft-save')  # TEMP
    nova.keys('ctrl-a')                 # (the file name box has the focus)
    time.sleep(2)
    nova.qmp.type(A + r'\data\deck.pptx')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(60)                      # (the file is written)
    show_screen(nova, 'deckcraft-saved')  # TEMP


SEVENZIP = r'C:\Programs\7-Zip\7z.exe'

APP = App('DeckCraft', '0.5.0',
          'https://github.com/storytold/deckcraft/releases/download/v0.5.0/deckcraft-0.5.0-windows-x64-portable.zip',
          'DeckCraft',
          [Test('install Mesa 3D', 'store install Mesa 3D', store='Mesa 3D', timeout=1200),
           Test('install DXVK', 'store install DXVK', store='DXVK', timeout=600),
           Test('install VKD3D-Proton', 'store install VKD3D-Proton', store='VKD3D-Proton', timeout=600),
           Test('install from the App Store', 'store install DeckCraft', store='DeckCraft', timeout=900),
           Test('main window', rf'start "{EXE}"', timeout=120),
           Test('saved .pptx', rf'{SEVENZIP} l {A}\data\deck.pptx',
                [r'ppt[/\\]slides[/\\]slide1\.xml'], timeout=120)],
          gui=True, store='DeckCraft', runtimes=['Mesa 3D', 'DXVK', 'VKD3D-Proton'], interact=drawn,
          closes=[save, 'alt-f4'], close_gap=10)
