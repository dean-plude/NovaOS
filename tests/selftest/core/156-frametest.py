# frametest: windows that draw their own title bar (egui's winit, Chromium, SumatraPDF): WM_NCCALCSIZE takes
# the title bar's place and the desktop draws none; the PS/2 mouse drags the program's own title bar and
# border (WM_NCHITTEST), winit's drag_window, a double click maximizes, its close button closes
# (tools/selftest.py's core suite)
import time


def _drag(nova, dx, dy):
    """Press the left button where the program put the pointer, move by (dx, dy) in steps, release"""
    nova.hmp('mouse_button 1')
    time.sleep(0.6)                         # (the program asks the desktop to move the window first)
    n = max(abs(dx), abs(dy)) // 10 or 1
    for i in range(1, n + 1):
        sx = dx * i // n - dx * (i - 1) // n
        sy = dy * i // n - dy * (i - 1) // n
        nova.hmp(f'mouse_move {sx} {sy}')
        time.sleep(0.1)
    time.sleep(0.4)
    nova.hmp('mouse_button 0')
    time.sleep(0.3)


def _double_click(nova):
    for _ in range(2):
        nova.hmp('mouse_button 1')
        time.sleep(0.05)
        nova.hmp('mouse_button 0')
        time.sleep(0.1)


def _click(nova):
    nova.hmp('mouse_button 1')
    time.sleep(0.2)
    nova.hmp('mouse_button 0')


DOC = ('`frametest` (windows that draw their own title bar: WM_NCCALCSIZE taking its place, the desktop drawing '
       'none, and keeping it, with the window\'s title in it; moved and resized from the program\'s own title bar and border, winit\'s drag_window, a double click '
       'maximizing, its own close button)')
TESTS = [
    Test('frametest', 'frametest', [r'frametest: \d+ passed, 0 failed'],
         acts=[(r'frametest: drag the title bar', lambda nova: _drag(nova, 60, 40)),
               (r'frametest: drag the left border', lambda nova: _drag(nova, -50, 0)),
               (r'frametest: drag the client area', lambda nova: _drag(nova, 30, 20)),
               (r'frametest: double-click the title bar', _double_click),
               (r'frametest: click the close button', _click)]),
]
