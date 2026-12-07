# reg export writes a .reg file as Windows does (UTF-16LE with a byte
# order mark, CRLF, "Windows Registry Editor Version 5.00"), findstr finds
# a value in it, and reg import puts a deleted key back from it: its
# string value and its subkey's DWORD.
DOC = '`reg export` and `reg import` (.reg files in regedit\'s UTF-16 format; findstr reads them)'
KEY = r'HKCU\Software\NovaRegFileTest'
TESTS = [
    Test('reg add a string value', rf'reg add {KEY} /v Greeting /t REG_SZ /d "needle in the registry" /f',
         [r'The operation completed successfully']),
    Test('reg add a subkey DWORD', rf'reg add {KEY}\Sub /v Count /t REG_DWORD /d 42 /f',
         [r'The operation completed successfully']),
    Test('reg export', rf'reg export {KEY} C:\Temp\regfile.reg /y', [r'The operation completed successfully']),
    Test('findstr in the exported file', r'findstr /n /c:needle C:\Temp\regfile.reg',
         [r'\d+:"Greeting"="needle in the registry"']),
    Test('reg delete the key', rf'reg delete {KEY} /f', [r'The operation completed successfully']),
    Test('reg import', r'reg import C:\Temp\regfile.reg', [r'The operation completed successfully']),
    Test('reg query after import', rf'reg query {KEY} /s',
         [r'Greeting +REG_SZ +needle in the registry', r'Count +REG_DWORD +0x2a']),
]
