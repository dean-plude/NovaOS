# a program started now has the variables the registry has now: the
# Terminal, which opened before, reads them again before "start" (the
# desktop does the same before it starts one: novaui.dll's UiFreshEnvironment)
DOC = 'a variable `reg add` puts in `HKCU\\Environment` reaches the next program started, and is gone from the one after `reg delete`'
WRITE = r'start cmd.exe /c "echo [%NOVA_FRESH%]>C:\Temp\freshenv.txt"'
TESTS = [
    Test('a new user variable', r'reg add HKCU\Environment /v NOVA_FRESH /t REG_SZ /d needle /f',
         [r'The operation completed successfully']),
    Test('start with it', WRITE, builtin=True, settle=2),
    Test('the program had it', r'findstr /c:"[needle]" C:\Temp\freshenv.txt', [r'\[needle\]']),
    Test('the variable deleted', r'reg delete HKCU\Environment /v NOVA_FRESH /f',
         [r'The operation completed successfully']),
    Test('start without it', WRITE, builtin=True, settle=2),
    Test('the program did not have it', r'findstr /v /c:needle C:\Temp\freshenv.txt', [r'\[']),
]
