# EffectCraft, ArtCraft's open-source motion graphics program (Rust, egui on
# wgpu), installed from the App Store as PhotoCraft is (886-photocraft.py).
# It draws its window with the built-in OpenGL (llvmpipe) and opens full
# screen on its welcome page with an untitled project.  New Composition
# there, and OK on its Composition Settings, make Comp 1, and the window,
# with Comp 1 open, must match tests/reference/effectcraft.png.  Then Save
# As (Ctrl+Shift+S) saves the project through its Save As box as
# C:\Apps\data\effect.ecproj, and Alt+F4 closes it.  Windowed.
import time

DOC = 'EffectCraft'
EXE = r'C:\Programs\EffectCraft\effectcraft-0.8.0-windows-x64-portable\effectcraft.exe'

def composition(nova, echo):
    """New Composition on its welcome page, and OK on its settings"""
    nova.click(390, 238)          # (New Composition)
    time.sleep(30)
    nova.keys('ret')              # (OK on Composition Settings: Comp 1, HDTV 1080)
    time.sleep(30)
    return None


def save(nova):
    """Save As (Ctrl+Shift+S): its own Save As box, then the path"""
    nova.keys('ctrl-shift-s')
    time.sleep(30)
    nova.keys('ctrl-a')           # (the file name box has the focus)
    time.sleep(2)
    nova.qmp.type(A + r'\data\effect.ecproj')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(30)                # (the project is written)


APP = App('EffectCraft', '0.8.0',
          'https://github.com/storytold/effectcraft/releases/download/v0.8.0/effectcraft-0.8.0-windows-x64-portable.zip',
          'EffectCraft', [Test('install from the App Store', 'store install EffectCraft', store='EffectCraft', timeout=900),
                          Test('main window', rf'start "{EXE}"', timeout=400),
                          Test('saved project', rf'dir {A}\data', [r'effect\.ecproj'], builtin=True)],
          gui=True, store='EffectCraft', interact=composition, closes=[save, 'alt-f4'], close_gap=10)
