# WordCraft, ArtCraft's open-source word processor (Rust, egui on wgpu),
# installed from the App Store as PhotoCraft is (886-photocraft.py).  It
# draws its window with the built-in OpenGL (llvmpipe) and opens a blank
# Document1 under its ribbon.  It starts beside the Terminal, so it is
# maximized (a double click on its title bar); then a line is typed into the
# document, and the window, with the line on its page, must match
# tests/reference/wordcraft.png.  Alt+F4 then asks whether to save the
# changes, and a click on Don't Save closes it.  Windowed.
import time

DOC = 'WordCraft'


def typed(nova, echo):
    """Its window maximized, then a line typed into the page"""
    maximize(nova)
    nova.click(640, 420)                # (in the page, below the ruler)
    time.sleep(5)
    nova.qmp.type('Hello from NovaOS')
    time.sleep(20)
    return None

EXE = r'C:\Programs\WordCraft\wordcraft-0.5.0-windows-x64-portable\wordcraft.exe'

APP = App('WordCraft', '0.5.0',
          'https://github.com/storytold/wordcraft/releases/download/v0.5.0/wordcraft-0.5.0-windows-x64-portable.zip',
          'WordCraft', [Test('install from the App Store', 'store install WordCraft', store='WordCraft', timeout=900),
                        Test('main window', rf'start "{EXE}"', timeout=400)],
          gui=True, store='WordCraft', interact=typed,
          closes=['alt-f4', lambda nova: nova.click(706, 380)], close_gap=10)
