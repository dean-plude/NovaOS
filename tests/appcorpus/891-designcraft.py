# DesignCraft, ArtCraft's open-source design tool (Rust, egui on wgpu), installed
# from the App Store as PhotoCraft is (886-photocraft.py).  Its Windows build
# draws only with Direct3D 12, so the App Store's Mesa 3D, DXVK and
# VKD3D-Proton are installed first, as a user without a GPU driver would:
# NovaOS's d3d12.dll hands the device to VKD3D-Proton on lavapipe, and wgpu
# compiles its shaders with NovaOS's d3dcompiler_47 (shader model 5.1, its
# sampler heap).  Its window must show its user interface (not stay black,
# as it did while egui's vertex shader was miscompiled: hlsltest's const
# copies) within ten minutes without KVM; then it is maximized
# (it starts beside the Terminal), and the window must match
# tests/reference/designcraft.png.  Windowed.
import os
import time

DOC = 'DesignCraft'
EXE = r'C:\Programs\DesignCraft\designcraft-0.6.0-windows-x64-portable\designcraft.exe'


def drawn(nova, echo):
    """The window (below its title bar, above the taskbar) stops being one flat
    colour (black) within ten minutes"""
    from PIL import Image, ImageStat
    f = os.path.join(nova.work, 'designcraft-drawn.png')
    for _ in range(60):
        time.sleep(10)
        nova.shot(f)
        g = Image.open(f).convert('L')
        w, h = g.size
        if ImageStat.Stat(g.crop((w // 6, h // 8, w, 7 * h // 8))).stddev[0] > 12:
            maximize(nova)            # (then it covers the Terminal, for the screenshot)
            return None
    return 'its window stayed one flat colour for ten minutes (nothing drawn)'


def make(nova):
    """A new Letter document, a rectangle on its page, then Ctrl+S (first look)"""
    nova.click(176, 490)                # (Letter)
    time.sleep(30)
    show_screen(nova, 'designcraft-new')    # TEMP: where the page and tools are
    nova.click(49, 245)                 # (the rectangle tool, it seems)
    time.sleep(3)
    nova.drag(500, 300, 640, 420)
    time.sleep(10)
    show_screen(nova, 'designcraft-drawn')  # TEMP
    nova.keys('ctrl-s')
    time.sleep(30)
    show_screen(nova, 'designcraft-save')   # TEMP
    nova.keys('ctrl-a')
    time.sleep(2)
    nova.qmp.type(A + r'\data\design')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(30)
    show_screen(nova, 'designcraft-saved')  # TEMP


APP = App('DesignCraft', '0.6.0',
          'https://github.com/storytold/designcraft/releases/download/v0.6.0/designcraft-0.6.0-windows-x64-portable.zip',
          'DesignCraft',
          [Test('install Mesa 3D', 'store install Mesa 3D', store='Mesa 3D', timeout=1200),
           Test('install DXVK', 'store install DXVK', store='DXVK', timeout=600),
           Test('install VKD3D-Proton', 'store install VKD3D-Proton', store='VKD3D-Proton', timeout=600),
           Test('install from the App Store', 'store install DesignCraft', store='DesignCraft', timeout=900),
           Test('main window', rf'start "{EXE}"', timeout=120),
           Test('saved document', rf'dir {A}\data', [r'design\.'], builtin=True)],
          gui=True, store='DesignCraft', runtimes=['Mesa 3D', 'DXVK', 'VKD3D-Proton'], interact=drawn,
          closes=[make, 'alt-f4'], close_gap=10)
