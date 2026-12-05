# aslrtest: where programs and DLLs are loaded.  A DYNAMIC_BASE image gets
# a base of its own each boot, the same in every process, and its header
# in memory gives that base.
DOC = ('`aslrtest` (ASLR: the program, kernel32 and ntdll are away from the bases their files ask for, memory and the first stack start at random places, '
       'their headers in memory give where they are, and a second process finds them at the same addresses)')
TESTS = [
    Test('aslrtest', 'aslrtest', [r'aslrtest: \d+ passed, 0 failed']),
    Test('aslrtest x86', r'C:\Programs\x86\aslrtest.exe', [r'aslrtest: \d+ passed, 0 failed']),
]
