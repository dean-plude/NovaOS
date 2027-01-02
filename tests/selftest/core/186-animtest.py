# animtest: uianimation.dll, the Windows Animation Manager (tools/selftest.py's core suite)
DOC = '`animtest`'
TESTS = [
    Test('animtest', 'animtest', [r'animtest: \d+ passed, 0 failed']),
    Test('animtest x86', r'C:\Programs\x86\animtest.exe', [r'animtest: \d+ passed, 0 failed']),
]
