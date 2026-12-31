# Notepad (userland/programs/notepad.c), the second built-in app to leave the
# kernel (docs/design/small-kernel.md): `start notepad` opens it as a program,
# what is typed can be copied, pasted and saved to Documents, and naming the
# file opens it again.  Then it is killed (`taskkill`): its window goes, the
# desktop and the Terminal carry on and the saved file is whole.
import os, re, sys, time

DOC = ('Notepad as a program of its own: text typed, copied, pasted and saved with Ctrl+S, the file opened '
       'again by name, and killing it leaves the desktop running and the file whole')

NOTE = 'a note from novaui '
state = {'why': 'Notepad was not driven'}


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
    path = r'C:\\Documents\\Untitled\.txt'
    try:
        at = len(_log(nova))
        nova.qmp.type('start notepad\n')
        _wait(nova, r'notepad: open, 0 bytes of a new file', at)
        time.sleep(2)
        nova.qmp.type(NOTE)
        for keys in (('ctrl', 'a'), ('ctrl', 'c'),
                     ('end',),                        # past the selection, which the paste would replace
                     ('ctrl', 'v'), ('ctrl', 's')):
            nova.qmp.key(*keys)
            time.sleep(0.3)
        _wait(nova, rf'notepad: saved {2 * len(NOTE)} bytes to {path}', at, 10)
        time.sleep(1)
        nova.shot(os.path.join(getattr(sys.modules['__main__'], 'OUT', '.'), 'notepad.png'))
        nova.qmp.key('alt', 'f4')
        _wait(nova, r'notepad: closed', at, 10)
        _wait(nova, r'\[UM\] notepad\.exe \(PID \d+\) exited with code 0 ', at, 10)
        time.sleep(1)

        at = len(_log(nova))
        nova.qmp.type('notepad C:\\Documents\\Untitled.txt\n')
        _wait(nova, rf'notepad: open, {2 * len(NOTE)} bytes of {path}', at)
        time.sleep(1)
        nova.qmp.key('alt', 'tab')                    # the keyboard back to the Terminal
        time.sleep(1)
        state['why'] = None
    except AssertionError as e:
        state['why'] = str(e)
        nova.shot(os.path.join(getattr(sys.modules['__main__'], 'OUT', '.'), 'notepad-failed.png'))
        nova.qmp.key('alt', 'f4')
        time.sleep(1)


TESTS = [
    Test('notepad', 'taskkill /f /im notepad.exe', [r'SUCCESS: .*"notepad\.exe"'], builtin=True, before=drive,
         check=lambda nova: state['why']),
    Test('after notepad was killed', 'type C:\\Documents\\Untitled.txt', [re.escape((NOTE * 2).rstrip())], builtin=True,
         boot_expect=[r'\[UM\] notepad\.exe \(PID \d+\) exited with code [1-9]']),
]
