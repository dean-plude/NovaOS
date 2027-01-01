# the mixer (audiodg.exe, Windows Audio) killed while a program plays: the
# tone goes on by itself once services.exe has started it again, so the
# program gets rid of all it had to play and the recording has the tone
# before and after the gap.
DOC = ('the mixer, `audiodg.exe`, killed while `soundtest` plays (the tone goes on once the service is back)')
TESTS = [
    Test('mixer killed', 'sudo cmd /d /c "start /b soundtest tone 523 5000 & ping -n 3 127.0.0.1 >nul & '
         'taskkill /f /im audiodg.exe & ping -n 10 127.0.0.1 >nul"',
         [r'SUCCESS: .*"audiodg\.exe"', r'played 110250 samples'], builtin=True, check=tones(523, 523)),
    Test('mixer is back', 'soundtest tone 587 1000', [r'played \d+ samples'], check=tones(523, 523, 587)),
]
