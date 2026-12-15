# Git Extensions 7.2.1 (a graphical front end for git, 64-bit, WinForms on
# .NET 10) installed the way a user gets it: the App Store's ".NET Runtime
# 10" and ".NET Desktop Runtime 10" first (GitExtensions.exe is a
# framework-dependent program: the app host finds Microsoft.NETCore.App
# and Microsoft.WindowsDesktop.App 10 in C:\Programs\dotnet), then its
# official portable zip, which the Store unpacks into
# C:\Programs\GitExtensions.  Its first window must match
# tests/reference/git extensions.png.  NovaOS's first WinForms program.
# Windowed; WinForms takes a while to come up without KVM.  Closing the
# language chooser does not end it: next comes its Yes/No question about
# usage data, which Alt+F4 leaves open as on Windows ("n" answers No).
# The App Store's Git (MinGit, C:\Programs\Git; staged as a runtime) comes
# first, and the App Store adds its cmd folder to the system Path as Git for
# Windows' installer does: Git Extensions finds git.exe under %ProgramFiles%
# itself, but its Settings dialog may then run plain "git", which without
# git on the Path left an error box that no key closes.
# Its settings check finds no user name and opens that Settings dialog, and
# after it its main window: an Alt+F4 each.
DOC = 'Git Extensions (WinForms on the App Store\'s .NET Desktop Runtime 10: its first window)'
GITEXT = r'C:\Programs\GitExtensions'

APP = App('Git Extensions', '7.2.1',
          'https://github.com/gitextensions/gitextensions/releases/download/v7.2.1/'
          'GitExtensions-Portable-x64-7.2.1.7-0aea2d6df.zip',
          'GitExtensions', [Test('install .NET 10', 'store install .NET Runtime 10', store='.NET Runtime 10',
                                 timeout=1200),
                            Test('install WinForms', 'store install .NET Desktop Runtime 10',
                                 store='.NET Desktop Runtime 10', timeout=1200),
                            Test('install Git', 'store install Git', store='Git', timeout=1200),
                            Test('git runs', r'C:\Programs\Git\cmd\git.exe --version', [r'git version 2\.']),
                            Test('git on the Path', 'cmd.exe /c git --version', [r'git version 2\.']),
                            # with no settings of the user's yet, git's own words, alone on its
                            # first line: Git Extensions takes exactly these as "none yet" and
                            # shows "Error getting config values" for anything else
                            Test('no user config', 'cmd.exe /c "git config list --global --includes --null 2>&1'
                                 ' | findstr /n ."',
                                 [r"1:fatal: unable to read config file '[^'\n]*': No such file or directory"]),
                            Test('install from the App Store', 'store install Git Extensions', store='Git Extensions',
                                 timeout=1200),
                            Test('its files', rf'cmd.exe /c "dir /s /b {GITEXT}"',
                                 [r'GitExtensions\\GitExtensions\.exe', r'GitExtensions\\GitCommands\.dll']),
                            Test('first window', rf'start {GITEXT}\GitExtensions.exe', timeout=420)],
          store='Git Extensions', gui=True, runtimes=['.NET Runtime 10', '.NET Desktop Runtime 10', 'Git'],
          closes=['alt-f4', 'n', 'alt-f4', 'alt-f4'], close_gap=90)
