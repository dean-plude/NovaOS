# PdfCraft, ArtCraft's open-source PDF workbench (Rust, egui on wgpu),
# installed from the App Store as PhotoCraft is (886-photocraft.py).  It
# draws its window with the built-in OpenGL (llvmpipe) and opens on its
# welcome page and tool list.  It starts beside the Terminal, so it is
# maximized (a double click on its title bar), and the window must match
# tests/reference/pdfcraft.png.  Windowed.
import time

DOC = 'PdfCraft'


def maximized(nova, echo):
    """Its window maximized"""
    maximize(nova)
    time.sleep(20)
    show_screen(nova, 'pdfcraft-opened')    # TEMP: did it open the PDF?
    return None

EXE = r'C:\Programs\PdfCraft\pdfcraft-0.6.0-windows-x64-portable\pdfcraft.exe'

APP = App('PdfCraft', '0.6.0',
          'https://github.com/storytold/pdfcraft/releases/download/v0.6.0/pdfcraft-0.6.0-windows-x64-portable.zip',
          'PdfCraft', [Test('install from the App Store', 'store install PdfCraft', store='PdfCraft', timeout=900),
                       Test('main window', rf'start "{EXE}" {A}\data\corpus.pdf', timeout=400)],
          gui=True, store='PdfCraft', interact=maximized)
