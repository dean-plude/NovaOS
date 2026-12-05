# OpenAL Soft 1.23.1, the App Store's OpenAL runtime (tools/appcorpus.py):
# the Store's button unpacks its two soft_oal.dll files into the system
# folders as OpenAL32.dll (bin\Win64 into System32, bin\Win32 into
# SysWOW64), as a game's own OpenAL installer would.  soundtest then loads
# OpenAL32.dll the way a game does, 64-bit and 32-bit, opens the default
# device and plays a 440 Hz sine on one source to its end; the tone must be
# in the sound NovaOS played (OpenAL Soft mixes it and sends it out through
# WASAPI, the backend it picks on Windows).
DOC = 'OpenAL Soft (the App Store installs it; 64- and 32-bit programs play a tone through it)'
import zipfile

SYSTEM = ('openal-soft-1.23.1-bin/bin/Win64/soft_oal.dll', 'openal-soft-1.23.1-bin/bin/Win32/soft_oal.dll')


def unpack(app, files, programs):
    """nothing to stage beyond the download: say which of the Store's
    system files (userland/store/catalog.json) the zip lacks, if any"""
    with zipfile.ZipFile(files[0]) as z:
        names = z.namelist()
    for want in SYSTEM:
        if want not in names:
            print(f'  OpenAL Soft: the zip has no {want}; its DLLs: ' +
                  ', '.join(n for n in names if n.lower().endswith('.dll')), flush=True)


APP = App('OpenAL Soft', '1.23.1', 'https://openal-soft.org/openal-binaries/openal-soft-1.23.1-bin.zip',
          'OpenAL', [Test('install from the App Store', 'store install OpenAL Soft', store='OpenAL Soft', timeout=600),
                     Test('64-bit OpenAL32.dll', r'soundtest.exe openal 440 1500',
                          [r'(?i)openal: C:\\Windows\\System32\\OpenAL32\.dll', r'openal: OpenAL Soft 1\.1 ALSOFT 1\.23\.1',
                           r'played in \d+ ms \(state 0x1014'], timeout=300),
                     Test('32-bit OpenAL32.dll', r'C:\Programs\x86\soundtest.exe openal 440 1500',
                          [r'(?i)openal: C:\\Windows\\(SysWOW64|System32)\\OpenAL32\.dll', r'played in \d+ ms \(state 0x1014'],
                          timeout=300)],
          store='OpenAL Soft', unpack=unpack, sound=(440, 1500))
