# VectorCraft, ArtCraft's open-source vector illustration program (Rust,
# egui on wgpu), installed from the App Store as PhotoCraft is
# (886-photocraft.py).  It draws its window with the built-in OpenGL
# (llvmpipe) and opens full screen on its welcome page (New file, Open and
# the page sizes to start from).  A new Letter page is made from it, and a
# rectangle is drawn on the page with the rectangle tool; the window, with
# the rectangle selected, must match tests/reference/vectorcraft.png.  Its
# own title bar sits under the desktop's.  Then Ctrl+S saves the drawing
# through the Save As dialog as C:\Apps\data\drawing.svg (its SVG Options,
# then OK), and Alt+F4 closes it (Don't Save, if it still asks).  The
# saved file must be SVG holding the rectangle.  Windowed.
import time

DOC = 'VectorCraft'
EXE = r'C:\Programs\VectorCraft\vectorcraft-0.9.0-windows-x64-portable\vectorcraft.exe'


def draw(nova, echo):
    """A new Letter page, then a rectangle dragged out on it"""
    nova.click(160, 365)                # (Letter, on the welcome page)
    time.sleep(20)
    nova.click(26, 192)                 # (the rectangle tool)
    time.sleep(3)
    nova.drag(420, 300, 560, 420)       # (in the page)
    time.sleep(10)
    return None


def save(nova):
    """Ctrl+S: the Save As dialog, its path (.svg), then OK on the SVG Options"""
    nova.keys('ctrl-s')
    time.sleep(30)
    nova.keys('ctrl-a')                 # (the file name box has the focus)
    time.sleep(2)
    nova.qmp.type(A + r'\data\drawing.svg')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(20)
    nova.click(793, 556)                # (OK, on its SVG Options)
    time.sleep(30)                      # (the file is written)


def dont_save(nova):
    """Don't Save, if it asks about the drawing (an SVG is an export)"""
    time.sleep(10)
    nova.click(605, 360)


APP = App('VectorCraft', '0.9.0',
          'https://github.com/storytold/vectorcraft/releases/download/v0.9.0/vectorcraft-0.9.0-windows-x64-portable.zip',
          'VectorCraft', [Test('install from the App Store', 'store install VectorCraft', store='VectorCraft', timeout=900),
                          Test('main window', rf'start "{EXE}"', timeout=400),
                          Test('saved .svg', rf'type {A}\data\drawing.svg', [r'<svg', r'<(rect|path)'], builtin=True)],
          gui=True, store='VectorCraft', interact=draw, closes=[save, 'alt-f4', dont_save], close_gap=10)
