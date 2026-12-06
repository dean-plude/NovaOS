# fd: Rust (MSVC) (tools/appcorpus.py).  The App Store's button installs
# it: its zip unpacks into C:\Programs\fd\fd-v10.2.0-x86_64-pc-windows-msvc.
DOC = 'fd (the App Store installs it)'
FD = r'C:\Programs\fd\fd-v10.2.0-x86_64-pc-windows-msvc\fd.exe'
APP = App('fd', '10.2.0',
          'https://github.com/sharkdp/fd/releases/download/v10.2.0/fd-v10.2.0-x86_64-pc-windows-msvc.zip',
          'fd', [Test('install from the App Store', 'store install fd', store='fd', timeout=300),
                 Test('fd --version', rf'{FD} --version', [r'fd 10\.2\.0']),
                 Test('fd find', rf'{FD} -e txt . {A}\data', [r'hello\.txt', r'notes\.txt'])],
          store='fd')
