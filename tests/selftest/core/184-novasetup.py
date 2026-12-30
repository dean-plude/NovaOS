# Install NovaOS (userland/programs/novasetup.c), out of the kernel
# (docs/design/small-kernel.md): `start setup` opens it as a program the
# desktop starts as administrator, and it lists the PC's disks; nothing is
# installed here (tests/selftest/devices does that with `install`).  Then
# Esc goes back and closes it.
import os, re, sys, time

DOC = 'the installer\'s window as a program of its own: opened with `start setup`, the PC\'s disks listed, closed with Esc'

state = {'why': 'the installer was not driven'}


def _wait(nova, pattern, after, timeout=30):
    for _ in range(int(timeout / 0.25)):
        if re.search(pattern, open(nova.serial_path, 'rb').read().decode('latin-1')[after:]):
            return
        time.sleep(0.25)
    raise AssertionError(f'no "{pattern}" on the log')


def drive(nova):
    out = getattr(sys.modules['__main__'], 'OUT', '.')
    at = len(open(nova.serial_path, 'rb').read())
    try:
        nova.qmp.type('start setup\n')
        _wait(nova, r'novasetup: open, page 0', at)
        time.sleep(1)
        nova.qmp.key('ret')
        _wait(nova, r'novasetup: [1-9]\d* disks', at)
        time.sleep(1)
        nova.shot(os.path.join(out, 'novasetup.png'))
        nova.qmp.key('esc')
        time.sleep(0.5)
        nova.qmp.key('esc')
        _wait(nova, r'\[UM\] novasetup\.exe \(PID \d+\) exited with code 0 ', at)
        time.sleep(1)
        log = open(nova.serial_path, 'rb').read().decode('latin-1')[at:]
        if re.search(r'\[UAC\] Consent prompt for [^\n]*novasetup', log):
            raise AssertionError('UAC asked before it opened')
        state['why'] = None
    except AssertionError as e:
        state['why'] = str(e)
        nova.shot(os.path.join(out, 'novasetup-failed.png'))
        nova.qmp.key('alt', 'f4')
        time.sleep(1)


TESTS = [
    Test('novasetup', 'echo the installer is closed', [r'the installer is closed'], builtin=True, before=drive,
         check=lambda nova: state['why']),
]
