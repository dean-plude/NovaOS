DOC = '`kbhittest` (`_kbhit` counts only a key pressed with a character, as Windows\' CRT: a key release or Shift alone waiting in the console\'s input does not, and `_getch` reads past them; 64- and 32-bit)'
TESTS = [
    Test('_kbhit and _getch x64', 'kbhittest', [r'kbhittest: \d+ passed, 0 failed']),
    Test('_kbhit and _getch x86', r'C:\Programs\x86\kbhittest.exe', [r'kbhittest: \d+ passed, 0 failed']),
]
