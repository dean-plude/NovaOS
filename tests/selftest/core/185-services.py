# services.exe watches the services (userland/programs/services.c,
# docs/design/small-kernel.md): the Print Spooler's process is killed and
# comes back by itself, and so does services.exe, started again by the
# desktop and watching the services that went on running: the Spooler is
# killed once more and comes back again.  svctest checks what a service's
# failure actions say (151-svctest.py).
import re, time

DOC = ('services.exe watching the services: a killed Print Spooler is started again after a second, a killed '
       'services.exe comes back and goes on watching')

state = {'why': 'nothing was killed'}


def _wait(nova, pattern, after, timeout=40):
    for _ in range(int(timeout / 0.25)):
        if re.search(pattern, open(nova.serial_path, 'rb').read().decode('latin-1')[after:]):
            return
        time.sleep(0.25)
    raise AssertionError(f'no "{pattern}" on the log')


def _kill(nova, exe, *then):
    at = len(open(nova.serial_path, 'rb').read())
    nova.run(f'sudo taskkill /f /im {exe}', 30)     # (they run as the system)
    for pattern in then:
        _wait(nova, pattern, at)
    time.sleep(1)


def drive(nova):
    try:
        _kill(nova, 'spoolsv.exe', r'\[SVC\] Spooler: ended unexpectedly \(1\), starting it again in 1000 ms',
              r'\[SVC\] Spooler: started again')
        _kill(nova, 'services.exe', r'\[SVC\] Watching [3-9] services')
        _kill(nova, 'spoolsv.exe', r'\[SVC\] Spooler: ended unexpectedly \(1\)', r'\[SVC\] Spooler: started again')
        state['why'] = None
    except AssertionError as e:
        state['why'] = str(e)


TESTS = [
    Test('services watched', 'sc query Spooler', [r'STATE\s+: 4\s+RUNNING'], before=drive,
         check=lambda nova: state['why'], elevated=True),
    Test('failure actions shown', 'sc qfailure Spooler', [r'RESET_PERIOD \(in seconds\)\s+: 600',
         r'RESTART -- Delay = 1000 milliseconds\.\s+RESTART -- Delay = 5000 milliseconds\.\s+'
         r'RESTART -- Delay = 30000 milliseconds\.\s+NONE -- Delay = 0'], elevated=True),
]
