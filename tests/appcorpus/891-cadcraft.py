# CADCraft, ArtCraft's open-source CAD program (Rust, egui on wgpu), installed
# from the App Store as PhotoCraft is (886-photocraft.py).  Its Windows build
# draws only with Direct3D 12, so the App Store's Mesa 3D, DXVK and
# VKD3D-Proton are installed first, as a user without a GPU driver would:
# NovaOS's d3d12.dll hands the device to VKD3D-Proton on lavapipe, and wgpu
# compiles its shaders with NovaOS's d3dcompiler_47 (shader model 5.1, its
# sampler heap).  Its window must show its user interface (not stay black,
# as it did while egui's vertex shader was miscompiled: hlsltest's const
# copies) within ten minutes without KVM; then it is maximized
# (it starts beside the Terminal), a line is drawn by typing LINE and its
# two points at its command line, and the window, with the line, must
# match tests/reference/cadcraft.png.  Then Ctrl+S saves the drawing
# through the Save dialog as C:\Apps\data\drawing.dxf, and Alt+F4 closes it
# with no "Save?".  The saved DXF must hold the LINE entity and its end
# point.  Windowed.
import os
import time

DOC = 'CADCraft'
EXE = r'C:\Programs\CADCraft\cadcraft-0.5.0-windows-x64-portable\cadcraft.exe'


def drawn(nova, echo):
    """The window (below its title bar, above the taskbar) stops being one flat
    colour (black) within ten minutes; then a line drawn at its command line"""
    from PIL import Image, ImageStat
    f = os.path.join(nova.work, 'cadcraft-drawn.png')
    for _ in range(60):
        time.sleep(10)
        nova.shot(f)
        g = Image.open(f).convert('L')
        w, h = g.size
        if ImageStat.Stat(g.crop((w // 6, h // 8, w, 7 * h // 8))).stddev[0] > 12:
            maximize(nova)            # (then it covers the Terminal, for the screenshot)
            nova.click(600, 675)      # (its command line)
            time.sleep(3)
            for cmd in ('LINE', '0,0', '100,50', ''):   # (a line from 0,0 to 100,50, then Enter to end it)
                nova.qmp.type(cmd)
                time.sleep(2)
                nova.keys('ret')
                time.sleep(3)
            time.sleep(5)
            return None
    return 'its window stayed one flat colour for ten minutes (nothing drawn)'


def save(nova):
    """Ctrl+S on the new drawing: the Save dialog, then its path (.dxf)"""
    nova.keys('ctrl-s')
    time.sleep(30)
    nova.keys('ctrl-a')                 # (the file name box has the focus)
    time.sleep(2)
    nova.qmp.type(A + r'\data\drawing.dxf')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(30)                      # (the file is written)


APP = App('CADCraft', '0.5.0',
          'https://github.com/storytold/cadcraft/releases/download/v0.5.0/cadcraft-0.5.0-windows-x64-portable.zip',
          'CADCraft',
          [Test('install Mesa 3D', 'store install Mesa 3D', store='Mesa 3D', timeout=1200),
           Test('install DXVK', 'store install DXVK', store='DXVK', timeout=600),
           Test('install VKD3D-Proton', 'store install VKD3D-Proton', store='VKD3D-Proton', timeout=600),
           Test('install from the App Store', 'store install CADCraft', store='CADCraft', timeout=900),
           Test('main window', rf'start "{EXE}"', timeout=120),
           Test('saved drawing', rf'type {A}\data\drawing.dxf', [r'(?m)^\s*LINE\s*$', r'(?m)^\s*11\s*\n\s*100(\.0+)?\s*$'], builtin=True)],
          gui=True, store='CADCraft', runtimes=['Mesa 3D', 'DXVK', 'VKD3D-Proton'], interact=drawn,
          closes=[save, 'alt-f4'], close_gap=10)
