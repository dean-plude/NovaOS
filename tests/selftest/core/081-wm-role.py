# A PE with the compositor's exact image receives the role only from the kernel's launch.
DOC = '`nova-wm.exe` denies role registration when launched from the Terminal'
TESTS = [
    Test('wm role denies ordinary launch', r'C:\Windows\System32\nova-wm.exe',
         [r'nova-wm: ordinary launch has no compositor role']),
]
