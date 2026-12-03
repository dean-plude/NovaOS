# traytest: icons in the notification area (Shell_NotifyIcon add, modify, delete, Shell_NotifyIconGetRect by id
# and by GUID, the ANSI form and the first short structure); a click and a right click on the icon reach the
# program as its callback message, before and after NIM_SETVERSION 4; a balloon shows, is clicked, and another
# runs out; 64- and 32-bit (tools/selftest.py's core suite)
import time


def _click(nova, button):
    """Press and release a mouse button where the program put the pointer (on its tray icon)"""
    nova.hmp(f'mouse_button {button}')
    time.sleep(0.3)
    nova.hmp('mouse_button 0')
    time.sleep(0.3)


DOC = ('`traytest` (icons in the notification area: Shell_NotifyIcon\'s add, modify and delete, the icon\'s place '
       'from Shell_NotifyIconGetRect by window and id or by GUID, the ANSI form and the first short structure; a '
       'click and a right click on the icon sent to the program as its callback message, before and after '
       'NIM_SETVERSION 4; a balloon shown and clicked, and one left to run out; 64- and 32-bit)')
_ACTS = [(r'traytest: click the icon', lambda nova: _click(nova, 1)),
         (r'traytest: right-click the icon', lambda nova: _click(nova, 2)),
         (r'traytest: click the balloon', lambda nova: _click(nova, 1))]
TESTS = [
    Test('traytest', 'traytest', [r'traytest: \d+ passed, 0 failed'], acts=_ACTS),
    Test('traytest x86', r'C:\Programs\x86\traytest.exe', [r'traytest: \d+ passed, 0 failed \(32-bit\)'], acts=_ACTS),
]
