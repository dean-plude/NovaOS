# Calendar (userland/programs/calendar.c), the first built-in app to leave
# the kernel (docs/design/small-kernel.md): `start calendar` opens it as a
# program, the Right and Left arrows turn the month, starting it again
# brings the open one forward instead of a second, and Alt+F4 closes it.
# Then it is opened once more and killed (`taskkill`): its window goes, and
# the desktop, the Terminal and the tests after this one carry on.
import os, re, sys, time

DOC = ('Calendar as a program of its own: opened from the Terminal, the arrows turn the month, a second start '
       'brings the open window forward, Alt+F4 closes it, and killing it leaves the desktop running')

MONTHS = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October',
          'November', 'December']
state = {'why': 'Calendar was not driven'}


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
    try:
        at = len(_log(nova))
        nova.qmp.type('start calendar\n')
        m = _wait(nova, r'calendar: open \((\w+) (\d+)\)', at)
        month, year = MONTHS.index(m.group(1)), int(m.group(2))
        time.sleep(2)
        nova.shot(os.path.join(getattr(sys.modules['__main__'], 'OUT', '.'), 'calendar.png'))
        nova.qmp.key('right')
        _wait(nova, rf'calendar: {MONTHS[(month + 1) % 12]} {year + (month == 11)}\b', at, 10)
        nova.qmp.key('left')
        _wait(nova, rf'calendar: {MONTHS[month]} {year}\b', at, 10)

        nova.qmp.key('alt', 'tab')                    # the keyboard back to the Terminal
        time.sleep(1)
        nova.qmp.type('start calendar\n')             # the open one comes forward: the next key is its
        time.sleep(2)
        again = len(_log(nova))
        nova.qmp.key('left')
        _wait(nova, rf'calendar: {MONTHS[(month - 1) % 12]} {year - (month == 0)}\b', again, 10)
        if len(re.findall(r'\[UM\] Started calendar\.exe', _log(nova)[at:])) != 1:
            raise AssertionError('a second Calendar started')
        nova.qmp.key('alt', 'f4')
        _wait(nova, r'calendar: closed', at, 10)
        _wait(nova, r'\[UM\] calendar\.exe \(PID \d+\) exited with code 0 ', at, 10)
        time.sleep(1)

        at = len(_log(nova))
        nova.qmp.type('start calendar\n')
        _wait(nova, r'calendar: open', at)
        time.sleep(1)
        nova.qmp.key('alt', 'tab')
        time.sleep(1)
        state['why'] = None
    except AssertionError as e:
        state['why'] = str(e)
        nova.shot(os.path.join(getattr(sys.modules['__main__'], 'OUT', '.'), 'calendar-failed.png'))
        nova.qmp.key('alt', 'f4')
        time.sleep(1)


TESTS = [
    Test('calendar', 'taskkill /f /im calendar.exe', [r'SUCCESS: .*"calendar\.exe"'], builtin=True, before=drive,
         check=lambda nova: state['why']),
    Test('after calendar was killed', 'echo the desktop carries on', [r'the desktop carries on'], builtin=True,
         boot_expect=[r'\[UM\] calendar\.exe \(PID \d+\) exited with code [1-9]']),
]
