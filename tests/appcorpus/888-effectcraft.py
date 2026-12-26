# EffectCraft, ArtCraft's open-source motion graphics program (Rust, egui on
# wgpu), installed from the App Store as PhotoCraft is (886-photocraft.py).
# It draws its window with the built-in OpenGL (llvmpipe) and opens full
# screen on its welcome page with an untitled project, which must match
# tests/reference/effectcraft.png.  Windowed.
import time

DOC = 'EffectCraft'
EXE = r'C:\Programs\EffectCraft\effectcraft-0.8.0-windows-x64-portable\effectcraft.exe'

def look(nova):
    """TEMP first look: New Composition, then Save As"""
    nova.click(390, 238)          # (New Composition)
    time.sleep(30)
    show_screen(nova, 'effectcraft-comp')
    nova.keys('ret')              # (its dialog's default button, if one)
    time.sleep(30)
    show_screen(nova, 'effectcraft-ret')
    nova.keys('ctrl-shift-s')
    time.sleep(30)
    show_screen(nova, 'effectcraft-saveas')


APP = App('EffectCraft', '0.8.0',
          'https://github.com/storytold/effectcraft/releases/download/v0.8.0/effectcraft-0.8.0-windows-x64-portable.zip',
          'EffectCraft', [Test('install from the App Store', 'store install EffectCraft', store='EffectCraft', timeout=900),
                          Test('main window', rf'start "{EXE}"', timeout=400),
                          Test('TEMP first look', r'cmd.exe /c "dir /b C:\Apps\data"', [r'TEMP-print-the-list'], timeout=120)],   # TEMP: fails on purpose
          gui=True, store='EffectCraft', closes=[look, 'escape', 'escape'], close_gap=5)
