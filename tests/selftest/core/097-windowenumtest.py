DOC = '`windowenumtest` (USER32 enumeration across desktop processes)'
TESTS = [
    Test('windowenumtest', 'windowenumtest', [r'windowenumtest: foreign HWND discovery and teardown passed']),
    Test('windowenumtest x86', r'C:\Programs\x86\windowenumtest.exe', [r'windowenumtest: foreign HWND discovery and teardown passed']),
]
