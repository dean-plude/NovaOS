# bat: Rust (MSVC) (tools/appcorpus.py; App, Test, A = C:\Apps given).
# The App Store's button installs it: its zip unpacks into
# C:\Programs\bat\bat-v0.25.0-x86_64-pc-windows-msvc.  It prints a file
# with line numbers, and lists the languages its built-in syntax set
# highlights (loading that set is what failed before NtCompareObjects).
# On a console bat pages that list through less whatever --paging says,
# and less waits for keys, so the list goes into a file that type shows.
DOC = 'bat (the App Store installs it)'
BAT = r'C:\Programs\bat\bat-v0.25.0-x86_64-pc-windows-msvc\bat.exe'
APP = App('bat', '0.25.0',
          'https://github.com/sharkdp/bat/releases/download/v0.25.0/bat-v0.25.0-x86_64-pc-windows-msvc.zip',
          'bat', [Test('install from the App Store', 'store install bat', store='bat', timeout=300),
                  Test('bat --version', rf'{BAT} --version', [r'bat 0\.25\.0']),
                  Test('bat a file', rf'{BAT} --paging=never --color=never --style=numbers {A}\data\hello.txt',
                       [r'2 +a needle in a haystack']),
                  Test('bat languages', rf'cmd.exe /c "{BAT} --list-languages > {A}\langs.txt & type {A}\langs.txt"',
                       [r'\bJSON\b', r'\bRust\b'])],
          store='bat')
