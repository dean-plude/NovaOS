# LightCraft, ArtCraft's open-source photo library and raw developer (Rust, egui on wgpu), installed
# from the App Store as PhotoCraft is (886-photocraft.py).  Its Windows build
# draws only with Direct3D 12, so the App Store's Mesa 3D, DXVK and
# VKD3D-Proton are installed first, as a user without a GPU driver would:
# NovaOS's d3d12.dll hands the device to VKD3D-Proton on lavapipe, and wgpu
# compiles its shaders with NovaOS's d3dcompiler_47 (shader model 5.1, its
# sampler heap).  Its window must show its user interface (not stay black,
# as it did while egui's vertex shader was miscompiled: hlsltest's const
# copies) within ten minutes without KVM; then it is maximized
# (it starts beside the Terminal), and the window must match
# tests/reference/lightcraft.png.  Windowed.
import os
import time

DOC = 'LightCraft'
EXE = r'C:\Programs\LightCraft\lightcraft-0.6.0-windows-x64-portable\lightcraft.exe'


def drawn(nova, echo):
    """The window (below its title bar, above the taskbar) stops being one flat
    colour (black) within ten minutes"""
    from PIL import Image, ImageStat
    f = os.path.join(nova.work, 'lightcraft-drawn.png')
    for _ in range(60):
        time.sleep(10)
        nova.shot(f)
        g = Image.open(f).convert('L')
        w, h = g.size
        if ImageStat.Stat(g.crop((w // 6, h // 8, w, 7 * h // 8))).stddev[0] > 12:
            maximize(nova)            # (then it covers the Terminal, for the screenshot)
            time.sleep(150)           # (its film strip's thumbnails, made one by one)
            return None
    return 'its window stayed one flat colour for ten minutes (nothing drawn)'


def edit(nova):
    """B&W on the photo, then its export (first look)"""
    nova.click(1063, 252)               # (B&W)
    time.sleep(20)
    nova.click(140, 52)                 # (the File menu)
    time.sleep(5)
    nova.click(186, 453)                # (Export...)
    time.sleep(20)
    nova.click(643, 641)                # (its Folder box: C:\Pictures\LightCraft Exports)
    time.sleep(2)
    nova.keys('ctrl-a')
    time.sleep(2)
    nova.qmp.type(A + r'\data')
    time.sleep(3)
    for i in range(5):                  # (its box is taller than the screen, and its buttons are below it:
        nova.keys('tab')                #  Tab from Folder, past Choose..., Subfolder and the three if-file-exists buttons)
        time.sleep(1)
    show_screen(nova, 'lightcraft-tab5')        # TEMP: is Skip focused?
    nova.keys('tab')
    time.sleep(1)
    show_screen(nova, 'lightcraft-tab6')        # TEMP
    nova.keys('tab')
    time.sleep(1)
    show_screen(nova, 'lightcraft-tab7')        # TEMP
    nova.keys('ret')
    time.sleep(30)
    show_screen(nova, 'lightcraft-after')       # TEMP


APP = App('LightCraft', '0.6.0',
          'https://github.com/storytold/lightcraft/releases/download/v0.6.0/lightcraft-0.6.0-windows-x64-portable.zip',
          'LightCraft',
          [Test('install Mesa 3D', 'store install Mesa 3D', store='Mesa 3D', timeout=1200),
           Test('install DXVK', 'store install DXVK', store='DXVK', timeout=600),
           Test('install VKD3D-Proton', 'store install VKD3D-Proton', store='VKD3D-Proton', timeout=600),
           Test('install from the App Store', 'store install LightCraft', store='LightCraft', timeout=900),
           Test('main window', rf'start "{EXE}"', timeout=120),
           Test('exported photo', r'cmd.exe /c "dir /b C:\Apps\data"', [r'TEMP-print-the-list'], timeout=120)],   # TEMP: fails on purpose, to print where the export went
          gui=True, store='LightCraft', runtimes=['Mesa 3D', 'DXVK', 'VKD3D-Proton'], interact=drawn,
          closes=[edit, 'alt-f4'], close_gap=10)
