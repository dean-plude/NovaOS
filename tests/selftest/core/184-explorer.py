# File Explorer (userland/programs/explorer.c), out of the kernel
# (docs/design/small-kernel.md): it opens a folder as a program, shows a file
# another program makes there by itself, copies, pastes and deletes, opens a
# file in the program for its type (Notepad) and goes up to C:'s root.  Then
# it is killed: the desktop carries on and the files are whole.  Its view is
# on the log ("[EXPLORER] PATH: rows A-B of N, ..."); its scroll bars are
# graphics/300-explorer-scroll.py's.
import os, re, sys, time

DOC = ('File Explorer as a program of its own: a folder that follows its changes, copy, paste and delete, '
       'a file opened by its type, and killing it leaves the desktop running')

state = {'why': 'File Explorer was not driven'}


def _log(nova):
    return open(nova.serial_path, 'rb').read().decode('latin-1')


def _wait(nova, pattern, after, timeout=30):
    for _ in range(int(timeout / 0.25)):
        m = re.search(pattern, _log(nova)[after:])
        if m:
            return m
        time.sleep(0.25)
    raise AssertionError(f'no "{pattern}" on the log')


def drive(nova):
    out = getattr(sys.modules['__main__'], 'OUT', '.')
    opened = False

    def view(folder, n, act):
        at = len(_log(nova))
        act()
        _wait(nova, rf'\[EXPLORER\] {re.escape(folder)}: rows \S+ of {n},', at)
        time.sleep(1)

    try:
        for line in ('md C:\\Exptest', 'echo the first file> C:\\Exptest\\one.txt'):
            nova.qmp.type(line + '\n')
            time.sleep(1)
        view('C:\\Exptest', 1, lambda: nova.qmp.type('start C:\\Exptest\n'))
        opened = True
        nova.qmp.key('alt', 'tab')                    # the Terminal: a file made while the folder is open
        time.sleep(1)
        view('C:\\Exptest', 2, lambda: nova.qmp.type('echo the second> C:\\Exptest\\two.txt\n'))
        nova.qmp.key('alt', 'tab')
        time.sleep(1)
        nova.qmp.key('home')
        nova.qmp.key('ctrl', 'c')
        time.sleep(0.5)
        view('C:\\Exptest', 3, lambda: nova.qmp.key('ctrl', 'v'))
        nova.shot(os.path.join(out, 'explorer.png'))
        view('C:\\Exptest', 2, lambda: nova.qmp.key('delete'))      # (the copy is selected)
        at = len(_log(nova))
        nova.qmp.key('home')
        nova.qmp.key('ret')
        _wait(nova, r'notepad: open, \d+ bytes of C:\\Exptest\\one\.txt', at)
        time.sleep(1)
        nova.qmp.key('alt', 'f4')
        _wait(nova, r'notepad: closed', at, 10)
        time.sleep(1)
        view('C:\\', r'\d+', lambda: nova.qmp.key('backspace'))
        nova.qmp.key('alt', 'tab')                    # the keyboard back to the Terminal
        time.sleep(1)
        state['why'] = None
    except AssertionError as e:
        state['why'] = str(e)
        print(f'    explorer: {e}', flush=True)       # (the test may end for another reason: the keyboard elsewhere)
        nova.shot(os.path.join(out, 'explorer-failed.png'))
        if opened:                                    # (else this would close the Terminal)
            nova.qmp.key('alt', 'f4')
        time.sleep(1)


TESTS = [
    Test('explorer', 'taskkill /f /im explorer.exe', [r'SUCCESS: .*"explorer\.exe"'], builtin=True, before=drive,
         check=lambda nova: state['why']),
    Test('after explorer was killed', 'type C:\\Exptest\\one.txt', [r'the first file'], builtin=True,
         boot_expect=[r'\[UM\] explorer\.exe \(PID \d+\) exited with code [1-9]']),
]
