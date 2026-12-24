# VectorCraft, ArtCraft's open-source vector illustration program (Rust,
# egui on wgpu), installed from the App Store as PhotoCraft is
# (886-photocraft.py).  It draws its window with the built-in OpenGL
# (llvmpipe) and opens full screen on its welcome page (New file, Open and
# the page sizes to start from), which must match
# tests/reference/vectorcraft.png.  Its own title bar sits under the
# desktop's.  Windowed.
import time

DOC = 'VectorCraft'


def draw(nova):
    """A new Letter page, a rectangle drawn on it, then Ctrl+S"""
    nova.click(160, 365)                # (Letter)
    time.sleep(20)
    show_screen(nova, 'vectorcraft-new')    # TEMP: where the page is
    nova.click(26, 192)                 # (the rectangle tool)
    time.sleep(3)
    nova.drag(420, 300, 560, 420)
    time.sleep(10)
    show_screen(nova, 'vectorcraft-drawn')  # TEMP
    nova.keys('ctrl-s')
    time.sleep(30)
    show_screen(nova, 'vectorcraft-save')   # TEMP
    nova.keys('ctrl-a')
    time.sleep(2)
    nova.qmp.type(A + r'\data\drawing.svg')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(30)
    show_screen(nova, 'vectorcraft-saved')  # TEMP

EXE = r'C:\Programs\VectorCraft\vectorcraft-0.9.0-windows-x64-portable\vectorcraft.exe'

APP = App('VectorCraft', '0.9.0',
          'https://github.com/storytold/vectorcraft/releases/download/v0.9.0/vectorcraft-0.9.0-windows-x64-portable.zip',
          'VectorCraft', [Test('install from the App Store', 'store install VectorCraft', store='VectorCraft', timeout=900),
                          Test('main window', rf'start "{EXE}"', timeout=400),
                          Test('saved file', rf'dir {A}\data', [r'drawing'], timeout=60)],
          gui=True, store='VectorCraft', closes=[draw, 'alt-f4'], close_gap=10)
