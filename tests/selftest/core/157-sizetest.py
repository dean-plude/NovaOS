# sizetest: resizing a window by its border keeps to the program's WM_GETMINMAXINFO limits (ptMinTrackSize,
# ptMaxTrackSize), the desktop's border and a program's own (SC_SIZE); a limit the program changes counts from
# its next size change; the program is told of each drag (WM_ENTERSIZEMOVE, WM_SIZING, WM_MOVING, WM_EXITSIZEMOVE)
# and a size it changes in WM_SIZING holds; maximized, a window keeps to ptMaxSize, ptMaxPosition and ptMaxTrackSize
# (tools/selftest.py's core suite)
import time


def _drag(nova, dx, dy):
    """Press the left button where the program put the pointer, move by (dx, dy) in steps, release, then F9"""
    nova.hmp('mouse_button 1')
    time.sleep(0.6)                         # (an own border: the program asks the desktop to resize first)
    n = max(abs(dx), abs(dy)) // 10 or 1
    for i in range(1, n + 1):
        sx = dx * i // n - dx * (i - 1) // n
        sy = dy * i // n - dy * (i - 1) // n
        nova.hmp(f'mouse_move {sx} {sy}')
        time.sleep(0.1)
    time.sleep(0.4)
    nova.hmp('mouse_button 0')
    time.sleep(0.5)
    nova.keys('f9')                         # (the program waits for it: the drag is over)


DOC = ('`sizetest` (resizing a window by its border keeps to the program\'s WM_GETMINMAXINFO limits: the desktop\'s '
       'border to the right and down, then back, a limit the program changes, and a program\'s own left border; the '
       'program told of each move and resize, and a size it changes in WM_SIZING; the largest size maximized)')
TESTS = [
    Test('sizetest', 'sizetest', [r'sizetest: \d+ passed, 0 failed'],
         acts=[(r'sizetest: drag the right border 300 right', lambda nova: _drag(nova, 300, 0)),
               (r'sizetest: drag the right border 400 left', lambda nova: _drag(nova, -400, 0)),
               (r'sizetest: drag the bottom border 200 down', lambda nova: _drag(nova, 0, 200)),
               (r'sizetest: drag the bottom border 300 up', lambda nova: _drag(nova, 0, -300)),
               (r'sizetest: drag the right border 300 right again', lambda nova: _drag(nova, 300, 0)),
               (r'sizetest: drag the title bar 100 right', lambda nova: _drag(nova, 100, 0)),
               (r'sizetest: drag the right border 130 right', lambda nova: _drag(nova, 130, 0)),
               (r'sizetest: drag the own left border 300 left', lambda nova: _drag(nova, -300, 0))]),
]
