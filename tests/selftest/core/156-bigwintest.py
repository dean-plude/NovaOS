# bigwintest: a top-level window asked for more than the screen is sized no bigger than WM_GETMINMAXINFO's
# ptMaxTrackSize (SM_CXMAXTRACK by default) when made and when SetWindowPos sizes it, as on Windows (egui's
# windows asked for more than a small screen); SPI_GETWORKAREA is the work area (tools/selftest.py's core suite)
DOC = ('`bigwintest` (windows asked for more than the screen: WM_GETMINMAXINFO first, with its defaults; held to '
       'SM_CXMAXTRACK or the program\'s own ptMaxTrackSize when made and by SetWindowPos; popups and child windows '
       'not; SPI_GETWORKAREA the work area; 64- and 32-bit)')
TESTS = [
    Test('bigwintest x64', 'bigwintest', [r'bigwintest: \d+ passed, 0 failed']),
    Test('bigwintest x86', r'C:\Programs\x86\bigwintest.exe', [r'bigwintest: \d+ passed, 0 failed']),
]
