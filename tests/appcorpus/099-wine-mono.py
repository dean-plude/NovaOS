# Wine Mono 9.4, the App Store's .NET Framework replacement (an MSI).
# TEMP look: what the MSI installs and where.
DOC = 'Wine Mono'

APP = App('Wine Mono', '9.4.0', 'https://dl.winehq.org/wine/wine-mono/9.4.0/wine-mono-9.4.0-x86.msi',
          'Wine Mono', [Test('install from the App Store', 'store install Wine Mono', store='Wine Mono', timeout=1200),
                        Test('TEMP look', r'cmd.exe /c "dir /b C:\Windows\mono & dir /b C:\Windows\mono\mono-2.0 & dir /b C:\Windows\mono\mono-2.0\bin & dir /b C:\Windows\mono\mono-2.0\lib & dir /b C:\Windows\mono\mono-2.0\lib\mono & dir /b C:\Windows\mono\mono-2.0\etc\mono & dir /b C:\Windows\System32\mscoree.dll & dir /b /s C:\Windows\mono\*.exe & C:\Windows\mono\mono-2.0\lib\mono\4.5\mcs.exe --version & C:\Windows\mono\mono-2.0\lib\mono\4.5\csc.exe -help"',
                             [r'TEMP never matches'], timeout=300)],
          store='Wine Mono')
