# Photos (userland/programs/photos.c), the third built-in app to leave the
# kernel (docs/design/small-kernel.md): opening a picture from the Terminal
# (`start FILE`, as File Explorer opens it) starts it as a program with that
# picture decoded, an icon with every image it holds, the arrow keys go to
# the next one and Esc to the folder's gallery.  Then it is killed.
import os, re, sys, time

DOC = ('Photos as a program of its own: an icon opened by name with all its images, the next picture with the '
       'arrow keys, the folder with Esc, and killing it leaves the desktop running')

state = {'why': 'Photos was not driven'}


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
    try:
        at = len(_log(nova))
        nova.qmp.type('start C:\\Pictures\\Nova.ico\n')
        _wait(nova, r'photos: Nova\.ico, [2-9] images, decoded', at)
        time.sleep(2)
        nova.shot(os.path.join(out, 'photos-icon.png'))
        nova.qmp.key('right')
        _wait(nova, r'photos: Sunset\.png, 1 images, decoded', at, 10)
        time.sleep(1)
        nova.qmp.key('esc')
        _wait(nova, r'photos: [2-9]\d* pictures in C:\\Pictures\b', at, 10)
        time.sleep(1)
        nova.shot(os.path.join(out, 'photos.png'))
        nova.qmp.key('alt', 'tab')                    # the keyboard back to the Terminal
        time.sleep(1)
        state['why'] = None
    except AssertionError as e:
        state['why'] = str(e)
        nova.shot(os.path.join(out, 'photos-failed.png'))
        nova.qmp.key('alt', 'f4')
        time.sleep(1)


TESTS = [
    Test('photos', 'taskkill /f /im photos.exe', [r'SUCCESS: .*"photos\.exe"'], builtin=True, before=drive,
         check=lambda nova: state['why']),
    Test('after photos was killed', 'echo the desktop carries on', [r'the desktop carries on'], builtin=True,
         boot_expect=[r'\[UM\] photos\.exe \(PID \d+\) exited with code [1-9]']),
]
