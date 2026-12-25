# cmd's dir with more than one name lists each of them, as Windows' dir
# does (it listed only the last, so "dir /s /b C:\*.jpg C:\*.jpeg" said
# File Not Found where only .jpg files were), bare and through folders.
DOC = "cmd's `dir` with several names (each one listed, with /b and /s)"
TESTS = [
    Test('dir of two names', r'cmd.exe /c "mkdir C:\Temp\dirtwo\sub & echo a> C:\Temp\dirtwo\one.txt & '
         r'echo b> C:\Temp\dirtwo\sub\two.log & dir /b C:\Temp\dirtwo\one.txt C:\Temp\dirtwo\nothing.dat C:\Temp\dirtwo\sub\two.log"',
         [r'\none\.txt', r'\ntwo\.log']),
    Test('dir /s /b of two patterns', r'cmd.exe /c "dir /s /b C:\Temp\dirtwo\*.txt C:\Temp\dirtwo\*.log"',
         [r'C:\\Temp\\dirtwo\\one\.txt', r'C:\\Temp\\dirtwo\\sub\\two\.log']),
]
