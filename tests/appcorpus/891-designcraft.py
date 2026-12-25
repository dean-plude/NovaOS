# DesignCraft, ArtCraft's open-source design tool (Rust, egui on wgpu), installed
# from the App Store as PhotoCraft is (886-photocraft.py).  Its Windows build
# draws only with Direct3D 12, so the App Store's Mesa 3D, DXVK and
# VKD3D-Proton are installed first, as a user without a GPU driver would:
# NovaOS's d3d12.dll hands the device to VKD3D-Proton on lavapipe, and wgpu
# compiles its shaders with NovaOS's d3dcompiler_47 (shader model 5.1, its
# sampler heap).  Its window must show its user interface (not stay black,
# as it did while egui's vertex shader was miscompiled: hlsltest's const
# copies) within ten minutes without KVM; then it is maximized
# (it starts beside the Terminal), a new Letter document is made and a
# rectangle drawn on its page with the rectangle tool, and the window, with
# the rectangle selected, must match tests/reference/designcraft.png.  Then
# Ctrl+S saves the document through its Save As dialog as
# C:\Apps\data\design.designcraft, and Alt+F4 closes it with no "Save?";
# the saved file must be there.  Windowed.
import os
import time

DOC = 'DesignCraft'
EXE = r'C:\Programs\DesignCraft\designcraft-0.6.0-windows-x64-portable\designcraft.exe'


def drawn(nova, echo):
    """The window (below its title bar, above the taskbar) stops being one flat
    colour (black) within ten minutes; then a new document, with a rectangle on its page"""
    from PIL import Image, ImageStat
    f = os.path.join(nova.work, 'designcraft-drawn.png')
    for _ in range(60):
        time.sleep(10)
        nova.shot(f)
        g = Image.open(f).convert('L')
        w, h = g.size
        if ImageStat.Stat(g.crop((w // 6, h // 8, w, 7 * h // 8))).stddev[0] > 12:
            maximize(nova)            # (then it covers the Terminal, for the screenshot)
            nova.click(176, 490)      # (Letter: a new document)
            time.sleep(30)
            nova.click(49, 245)       # (the rectangle tool)
            time.sleep(3)
            nova.drag(500, 300, 640, 420)   # (on its page)
            time.sleep(10)
            return None
    return 'its window stayed one flat colour for ten minutes (nothing drawn)'


def save(nova):
    """Ctrl+S on the new document: the Save As dialog, then its path"""
    nova.keys('ctrl-s')
    time.sleep(30)
    nova.keys('ctrl-a')                 # (the file name box has the focus)
    time.sleep(2)
    nova.qmp.type(A + r'\data\design.designcraft')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(30)                      # (the file is written)


APP = App('DesignCraft', '0.6.0',
          'https://github.com/storytold/designcraft/releases/download/v0.6.0/designcraft-0.6.0-windows-x64-portable.zip',
          'DesignCraft',
          [Test('install Mesa 3D', 'store install Mesa 3D', store='Mesa 3D', timeout=1200),
           Test('install DXVK', 'store install DXVK', store='DXVK', timeout=600),
           Test('install VKD3D-Proton', 'store install VKD3D-Proton', store='VKD3D-Proton', timeout=600),
           Test('install from the App Store', 'store install DesignCraft', store='DesignCraft', timeout=900),
           Test('main window', rf'start "{EXE}"', timeout=120),
           Test('saved document', rf'dir {A}\data', [r'design\.designcraft'], builtin=True)],
          gui=True, store='DesignCraft', runtimes=['Mesa 3D', 'DXVK', 'VKD3D-Proton'], interact=drawn,
          closes=[save, 'alt-f4'], close_gap=10)
