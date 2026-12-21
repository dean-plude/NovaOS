# Git Extensions 7.2.1 (a graphical front end for git, 64-bit, WinForms on
# .NET 10) installed the way a user gets it: one Get in the App Store,
# which installs what its listing requires first, ".NET Runtime 10",
# ".NET Desktop Runtime 10" and Git (GitExtensions.exe is a
# framework-dependent program: the app host finds Microsoft.NETCore.App
# and Microsoft.WindowsDesktop.App 10 in C:\Programs\dotnet), then its
# official portable zip, which the Store unpacks into
# C:\Programs\GitExtensions.  NovaOS's first WinForms program.
# Windowed; WinForms takes a while to come up without KVM.  Closing the
# language chooser (its first window) does not end it: next comes its
# Yes/No question about usage data, which Alt+F4 leaves open as on Windows ("n" answers No).
# The App Store's Git (MinGit, C:\Programs\Git; staged as a runtime) comes
# in that Get, and the App Store adds its cmd folder to the system Path as Git for
# Windows' installer does: Git Extensions finds git.exe under %ProgramFiles%
# itself, but its Settings dialog may then run plain "git", which without
# git on the Path left an error box that no key closes.
# Then git itself is given a user name and e-mail, clones the corpus's
# sample repository into C:\Documents\repo and commits a file there, and
# Git Extensions opens that repository (GitExtensions.exe browse): after
# the language chooser (Alt+F4), the usage data question ("n") and its
# Settings checklist (Alt+F4; no merge or diff tool is set up), its main
# window shows the repository's three commits, which must match
# tests/reference/git extensions.png.
import time
DOC = 'Git Extensions (WinForms on the App Store\'s .NET Desktop Runtime 10: opens a repository)'
GITEXT = r'C:\Programs\GitExtensions'
REPO = r'C:\Documents\repo'


def first_start(nova, echo):
    """The language chooser (Alt+F4), No to the usage data question, then
    the Settings checklist (Alt+F4); then the repository's window comes up"""
    time.sleep(30)
    nova.keys('alt-f4')
    time.sleep(90)
    nova.keys('n')
    time.sleep(120)
    nova.keys('alt-f4')
    time.sleep(120)
    return None


APP = App('Git Extensions', '7.2.1',
          'https://github.com/gitextensions/gitextensions/releases/download/v7.2.1/'
          'GitExtensions-Portable-x64-7.2.1.7-0aea2d6df.zip',
          'GitExtensions', [Test('install from the App Store', 'store install Git Extensions', store='Git Extensions',
                                 timeout=3600),
                            Test('git runs', r'C:\Programs\Git\cmd\git.exe --version', [r'git version 2\.']),
                            Test('git on the Path', 'cmd.exe /c git --version', [r'git version 2\.']),
                            # with no settings of the user's yet, git's own words, alone on its
                            # first line: Git Extensions takes exactly these as "none yet" and
                            # shows "Error getting config values" for anything else
                            Test('no user config', 'cmd.exe /c "git config list --global --includes --null 2>&1'
                                 ' | findstr /n ."',
                                 [r"1:fatal: unable to read config file '[^'\n]*': No such file or directory"]),
                            Test('its files', rf'cmd.exe /c "dir /s /b {GITEXT}"',
                                 [r'GitExtensions\\GitExtensions\.exe', r'GitExtensions\\GitCommands\.dll']),
                            Test('git user', 'cmd.exe /c "git config --global user.name NovaOS'
                                 ' && git config --global user.email ci@novaos.invalid && git config --global user.name"',
                                 [r'NovaOS']),
                            Test('git clone', rf'cmd.exe /c "git clone {A}\data\src.git {REPO}"', [r'Cloning into']),
                            # (a fixed date, so the commit list looks the same every night)
                            Test('git commit', rf'cmd.exe /c "cd /d {REPO} && echo from NovaOS> nova.txt && git add nova.txt'
                                 rf' && set GIT_AUTHOR_DATE=2026-01-02T00:00:00Z&& set GIT_COMMITTER_DATE=2026-01-02T00:00:00Z'
                                 rf'&& git commit -m "Add a note from NovaOS""', [r'1 file changed']),
                            Test('browse the repository', rf'start {GITEXT}\GitExtensions.exe browse {REPO}',
                                 timeout=420)],
          store='Git Extensions', gui=True, runtimes=['.NET Runtime 10', '.NET Desktop Runtime 10', 'Git'],
          interact=first_start, closes=['alt-f4'], close_gap=90)
