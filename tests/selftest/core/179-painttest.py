# painttest: the standard controls paint into a DC handed over in WM_PAINT's
# wParam, as Windows' controls do.  Delphi's VCL double buffers (WinSCP,
# HeidiSQL): it calls BeginPaint itself, sends the control WM_PAINT with a
# memory DC and copies that DC to the screen.  Edit, button, check box,
# static, list box, combo box, scroll bar, tree view, list view, header,
# progress bar, status bar, tab control, trackbar, up-down, link and
# toolbar each draw into the memory DC (their text too), and WM_PAINT with
# no DC still paints and validates the window.  Last, a window that
# invalidates itself in every WM_PAINT (ShareX's region capture) must still
# get its frames to the screen.  64- and 32-bit.
DOC = '`painttest` (standard and common controls paint into the DC in WM_PAINT\'s wParam, as VCL\'s double buffering needs; a self-invalidating window\'s frames reach the screen; 64- and 32-bit)'
TESTS = [
    Test('painttest x64', 'painttest', [r'painttest: \d+ passed, 0 failed \(64-bit\)'], timeout=120),
    Test('painttest x86', r'C:\Programs\x86\painttest.exe', [r'painttest: \d+ passed, 0 failed \(32-bit\)'], timeout=120),
]
