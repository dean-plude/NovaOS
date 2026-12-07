# HandBrake 1.9.0 (video transcoder, 64-bit, WPF on .NET 8) installed the
# way a user gets it: the App Store's ".NET Runtime 8" and ".NET Desktop
# Runtime 8" first (HandBrake.exe is a framework-dependent single-file
# program: the app host finds Microsoft.NETCore.App and
# Microsoft.WindowsDesktop.App 8 in C:\Programs\dotnet), then HandBrake's
# official zip, which the Store unpacks into C:\Programs\HandBrake (the
# zip's own HandBrake folder holds HandBrake.exe, its worker and hb.dll).
# HandBrake starts with no source chosen: its main window (the Source
# Selection pane over the empty queue) must match
# tests/reference/handbrake.png.  Nothing is encoded.
# Windowed; WPF takes a while to come up without a GPU.
DOC = 'HandBrake (WPF on the App Store\'s .NET Desktop Runtime 8: its main window)'
HANDBRAKE = r'C:\Programs\HandBrake\HandBrake'

APP = App('HandBrake', '1.9.0',
          'https://github.com/HandBrake/HandBrake/releases/download/1.9.0/HandBrake-1.9.0-x86_64-Win_GUI.zip',
          'HandBrake', [Test('install .NET 8', 'store install .NET Runtime 8', store='.NET Runtime 8', timeout=1200),
                        Test('install WPF', 'store install .NET Desktop Runtime 8', store='.NET Desktop Runtime 8',
                             timeout=1200),
                        Test('install from the App Store', 'store install HandBrake', store='HandBrake', timeout=1200),
                        Test('its files', rf'cmd.exe /c "dir /s /b C:\Programs\HandBrake"',
                             [r'HandBrake\\HandBrake\\HandBrake\.exe', r'HandBrake\\HandBrake\\hb\.dll']),
                        Test('main window', rf'start {HANDBRAKE}\HandBrake.exe', timeout=420)],
          store='HandBrake', gui=True, runtimes=['.NET Runtime 8', '.NET Desktop Runtime 8'])
