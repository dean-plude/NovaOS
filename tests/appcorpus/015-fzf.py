# fzf: Go (tools/appcorpus.py; App, Test, A = C:\Apps given).  The App
# Store's button installs it: its zip unpacks into C:\Programs\fzf.  It
# filters lines piped to it from cmd.exe (--filter: no interactive screen).
DOC = 'fzf (the App Store installs it)'
FZF = r'C:\Programs\fzf\fzf.exe'
APP = App('fzf', '0.62.0',
          'https://github.com/junegunn/fzf/releases/download/v0.62.0/fzf-0.62.0-windows_amd64.zip',
          'fzf', [Test('install from the App Store', 'store install fzf', store='fzf', timeout=300),
                  Test('fzf --version', rf'{FZF} --version', [r'0\.62\.0']),
                  Test('fzf filter', rf'cmd.exe /c "type {A}\data\hello.txt | {FZF} --filter=hystck"',
                       [r'a needle in a haystack'])],
          store='fzf')
