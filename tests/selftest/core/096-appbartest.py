DOC = '`appbartest` (canonical app-bar registration, stacked work-area reservations, notifications and HWND cleanup)'
TESTS = [
    Test('appbartest', 'appbartest', [r'appbartest: reservations and HWND cleanup passed']),
    Test('appbartest x86', r'C:\Programs\x86\appbartest.exe', [r'appbartest: reservations and HWND cleanup passed']),
]
