# Neovim: C (MSVC) (tools/appcorpus.py; App, Test, A = C:\Apps given).
# The App Store's button installs it: its zip unpacks into
# C:\Programs\Neovim\nvim-win64.  Without its screen (--headless) it
# opens a file, writes two lines, sorts them and saves it; cmd.exe's type
# reads the file back.  (Editing on its screen was checked by hand.)
DOC = 'Neovim (the App Store installs it; edits, sorts and saves a file)'
NVIM = r'C:\Programs\Neovim\nvim-win64\bin\nvim.exe'
APP = App('Neovim', '0.11.5', 'https://github.com/neovim/neovim/releases/download/v0.11.5/nvim-win64.zip',
          'Neovim', [Test('install from the App Store', 'store install Neovim', store='Neovim', timeout=600),
                     Test('nvim --version', rf'{NVIM} --version', [r'NVIM v0\.11\.5']),
                     Test('nvim edits a file', rf'{NVIM} --headless --clean -c "e {A}\nv.txt|call setline(1,'
                          r"['nvim b','nvim a'])|sort|w|qa!" + '"', [], timeout=300),
                     Test('the saved file', rf'cmd.exe /c type {A}\nv.txt', [r'nvim a\r?\nnvim b'])],
          store='Neovim')
