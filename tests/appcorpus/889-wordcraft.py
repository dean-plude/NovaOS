# WordCraft, ArtCraft's open-source word processor (Rust, egui on wgpu),
# installed from the App Store as PhotoCraft is (886-photocraft.py).  It
# draws its window with the built-in OpenGL (llvmpipe) and opens a blank
# Document1 under its ribbon.  It starts beside the Terminal, so it is
# maximized (a double click on its title bar); then a line is typed into the
# document, and the window, with the line on its page, must match
# tests/reference/wordcraft.png.  Then Ctrl+S saves the document through
# the Save dialog (Windows' own, IFileSaveDialog, as WordCraft asks for it)
# as C:\Apps\data\hello.docx, and Alt+F4 closes it with no "Save?".
# 7-Zip then reads the saved file back: its document.xml must hold the
# typed line.  Windowed.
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


def save(nova):
    """Ctrl+S on the new document: the Save dialog, then its path"""
    nova.keys('ctrl-s')
    time.sleep(60)
    nova.keys('ctrl-a')                 # (the file name box has the focus)
    time.sleep(2)
    nova.qmp.type(A + r'\data\hello.docx')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(60)                      # (the file is written)


SEVENZIP = r'C:\Programs\7-Zip\7z.exe'
EXE = r'C:\Programs\WordCraft\wordcraft-0.5.0-windows-x64-portable\wordcraft.exe'

APP = App('WordCraft', '0.5.0',
          'https://github.com/storytold/wordcraft/releases/download/v0.5.0/wordcraft-0.5.0-windows-x64-portable.zip',
          'WordCraft', [Test('install from the App Store', 'store install WordCraft', store='WordCraft', timeout=900),
                        Test('main window', rf'start "{EXE}"', timeout=400),
                        Test('saved .docx', rf'{SEVENZIP} e -so {A}\data\hello.docx word/document.xml',
                             [r'Hello from NovaOS'], timeout=120)],
          gui=True, store='WordCraft', interact=typed, closes=[save, 'alt-f4'], close_gap=10)
