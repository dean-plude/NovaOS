# An ordinary copy of the exact compositor image also lacks surface authority.
DOC = '`nova-wm.exe` denies role registration when launched from the Terminal'
TESTS = [
    Test('wm role denies ordinary launch', r'C:\Windows\System32\nova-wm.exe',
         [r'nova-wm: ordinary launch denied surface list and copy',
          r'nova-wm: ordinary launch has no compositor role']),
]
