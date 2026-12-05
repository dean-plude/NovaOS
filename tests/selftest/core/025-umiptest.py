# umiptest: SGDT, SIDT, SLDT, STR and SMSW in a program.  With UMIP on
# they fault and the kernel carries them out with the descriptor tables'
# addresses left out; a program still gets Windows' limits and selectors.
DOC = ('`umiptest` (SGDT, SIDT, SLDT, STR and SMSW give Windows\' limits and selectors; with UMIP on the '
       'kernel carries them out and keeps the GDT and IDT addresses to itself)')
TESTS = [
    Test('umiptest', 'umiptest', [r'umiptest: \d+ passed, 0 failed']),
    Test('umiptest x86', r'C:\Programs\x86\umiptest.exe', [r'umiptest: \d+ passed, 0 failed']),
]
