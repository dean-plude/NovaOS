# ripgrep: Rust (MSVC) (tools/appcorpus.py; App, Test, A = C:\Apps given).
# The App Store's button installs it: its zip unpacks into
# C:\Programs\ripgrep\ripgrep-14.1.1-x86_64-pc-windows-msvc.
DOC = 'ripgrep (the App Store installs it)'
RG = r'C:\Programs\ripgrep\ripgrep-14.1.1-x86_64-pc-windows-msvc\rg.exe'
APP = App('ripgrep', '14.1.1',
          'https://github.com/BurntSushi/ripgrep/releases/download/14.1.1/ripgrep-14.1.1-x86_64-pc-windows-msvc.zip',
          'rg', [Test('install from the App Store', 'store install ripgrep', store='ripgrep', timeout=300),
                 Test('rg --version', rf'{RG} --version', [r'ripgrep 14\.1\.1']),
                 Test('rg search', rf'{RG} -n needle {A}\data', [r'hello\.txt\r?\n2:a needle in a haystack'])],
          store='ripgrep')
