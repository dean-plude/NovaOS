# GridCraft, ArtCraft's open-source spreadsheet (Rust, egui on wgpu), installed
# from the App Store as PhotoCraft is (886-photocraft.py).  Its Windows build
# draws only with Direct3D 12, so the App Store's Mesa 3D, DXVK and
# VKD3D-Proton are installed first, as a user without a GPU driver would:
# NovaOS's d3d12.dll hands the device to VKD3D-Proton on lavapipe, and wgpu
# compiles its shaders with NovaOS's d3dcompiler_47 (shader model 5.1, its
# sampler heap).  Its window must show its user interface (not stay black,
# as it did while egui's vertex shader was miscompiled: hlsltest's const
# copies) within ten minutes without KVM; then it is maximized
# (it starts beside the Terminal), two numbers and their sum are typed into
# A1:A3 (Ctrl+Home first), and the window, with 42 in A3, must match
# tests/reference/gridcraft.png.  Then Ctrl+S saves the workbook through
# the Save dialog (Windows' own, IFileSaveDialog, as GridCraft asks for it)
# as C:\Apps\data\gridcraft.xlsx, and Alt+F4 closes it with no "Save?".
# 7-Zip then reads the saved sheet back: it must hold the numbers and the
# formula.  Windowed.
import os
import time

DOC = 'GridCraft'
EXE = r'C:\Programs\GridCraft\gridcraft-0.5.0-windows-x64-portable\gridcraft.exe'


def drawn(nova, echo):
    """The window (below its title bar, above the taskbar) stops being one flat
    colour (black) within ten minutes"""
    from PIL import Image, ImageStat
    f = os.path.join(nova.work, 'gridcraft-drawn.png')
    for _ in range(60):
        time.sleep(10)
        nova.shot(f)
        g = Image.open(f).convert('L')
        w, h = g.size
        if ImageStat.Stat(g.crop((w // 6, h // 8, w, 7 * h // 8))).stddev[0] > 12:
            show_screen(nova, 'gridcraft before maximize')   # (TEMP: row heights before and after)
            maximize(nova)            # (then it covers the Terminal, for the screenshot)
            show_screen(nova, 'gridcraft maximized')
            nova.click(53, 290)       # (into the grid; this click on A1 selects A3, as clicks land low in
            time.sleep(5)             # the maximized window: about 1.16 times as far down as they are)
            nova.keys('ctrl-home')    # (A1)
            time.sleep(5)
            for ch in '20\n22\n=SUM(A1:A2)\n':
                nova.qmp.type(ch)     # (one key a frame: it draws a few frames a second, and keys that
                time.sleep(1)         # come within one frame reach it out of order, Enter after the text)
            time.sleep(20)
            return None
    return 'its window stayed one flat colour for ten minutes (nothing drawn)'


def save(nova):
    """Ctrl+S on the new workbook: the Save dialog, then its path"""
    nova.keys('ctrl-s')
    time.sleep(60)
    nova.keys('ctrl-a')                 # (the file name box has the focus)
    time.sleep(2)
    nova.qmp.type(A + r'\data\gridcraft.xlsx')
    time.sleep(3)
    nova.keys('ret')
    time.sleep(60)                      # (the file is written)


SEVENZIP = r'C:\Programs\7-Zip\7z.exe'

APP = App('GridCraft', '0.5.0',
          'https://github.com/storytold/gridcraft/releases/download/v0.5.0/gridcraft-0.5.0-windows-x64-portable.zip',
          'GridCraft',
          [Test('install Mesa 3D', 'store install Mesa 3D', store='Mesa 3D', timeout=1200),
           Test('install DXVK', 'store install DXVK', store='DXVK', timeout=600),
           Test('install VKD3D-Proton', 'store install VKD3D-Proton', store='VKD3D-Proton', timeout=600),
           Test('install from the App Store', 'store install GridCraft', store='GridCraft', timeout=900),
           Test('main window', rf'start "{EXE}"', [r'TEMP: fail to print the log \(#739\)'], timeout=120),
           Test('saved .xlsx', rf'{SEVENZIP} e -so {A}\data\gridcraft.xlsx xl/worksheets/sheet1.xml',
                [r'<v>20</v>', r'<v>22</v>', r'SUM\(A1:A2\)', r'<v>42</v>'], timeout=120)],
          gui=True, store='GridCraft', runtimes=['Mesa 3D', 'DXVK', 'VKD3D-Proton'], interact=drawn,
          closes=[save, 'alt-f4'], close_gap=10)
