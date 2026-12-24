# HandBrake 1.9.0 (video transcoder, 64-bit, WPF on .NET 8) installed the
# way a user gets it: the App Store's ".NET Runtime 8" and ".NET Desktop
# Runtime 8" first (HandBrake.exe is a framework-dependent single-file
# program: the app host finds Microsoft.NETCore.App and
# Microsoft.WindowsDesktop.App 8 in C:\Programs\dotnet), then HandBrake's
# official zip, which the Store unpacks into C:\Programs\HandBrake (the
# zip's own HandBrake folder holds HandBrake.exe, its worker and hb.dll).
# HandBrake is started with a clip on its command line
# (C:\Apps\HandBrake\clip.mp4: 2 s of SMPTE colour bars with a 440 Hz tone,
# H.264 and AAC, made here with ffmpeg), so it scans it as it comes up;
# Ctrl+E then starts the encode with the default preset (Fast 1080p30).
# On a machine with four or more processors HandBrake encodes in its
# worker process (HandBrake.Worker.exe, which hb.dll runs in) and drives it
# over HTTP on 127.0.0.1:8037, the worker listening with .NET's
# HttpListener on NovaOS's httpapi.dll; most PCs take that path, so the
# test does too: DOTNET_PROCESSOR_COUNT=4 in the user's environment (the
# registry's, which the Terminal's programs start with) makes .NET report
# four processors in the test's two-processor machine, and the kernel's
# log must show HandBrake.Worker.exe started (HandBrake tells the worker
# not to write a log file of its own).
# The main window, with the clip as its source and the encode done, must
# match tests/reference/handbrake.png.  The encode names the video after
# the clip in the Videos folder (C:\Videos\Clip.mp4) and writes its log to
# C:\AppData\Roaming\HandBrake\logs, where the muxer's summary must show
# frames written.  An encode that has not finished in ten minutes (it
# usually takes one) fails the test with the worker's threads, from the
# dump Ctrl+Alt+F12 writes to the kernel log.  Windowed; WPF takes a while
# to come up without a GPU.
import os, subprocess, time

DOC = 'HandBrake (WPF on the App Store\'s .NET Desktop Runtime 8: encodes an H.264 and AAC clip in its worker process, over HTTP)'
HANDBRAKE = r'C:\Programs\HandBrake\HandBrake'


def unpack(app, files, programs):
    """the clip to encode, in C:\\Apps\\HandBrake; the Store installs HandBrake"""
    dest = os.path.join(os.path.dirname(programs), 'Apps', app.dir)
    os.makedirs(dest, exist_ok=True)
    subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-y',
                    '-f', 'lavfi', '-i', 'smptebars=d=2:s=160x120:r=10',
                    '-f', 'lavfi', '-i', 'sine=f=440:d=2',
                    '-c:v', 'libx264', '-preset', 'ultrafast', '-c:a', 'aac',
                    os.path.join(dest, 'clip.mp4')], check=True)


def encode(nova, echo):
    """The scan of the clip is done by now (the window had the test's
    whole start-up time): start the encode and wait until the window
    shows it done (as tests/reference/handbrake.png does), up to 10
    minutes, as the encode's time varies from run to run"""
    nova.keys('ctrl-e')
    waited = until_like_reference(nova, 'handbrake.png', 600, least=60)
    if waited >= 600:                   # (it usually takes a minute: the worker's threads, for the report)
        nova.keys('ctrl-alt-f12')
        time.sleep(10)
        return 'did not finish encoding in 10 minutes'
    print(f'  encode done in about {waited} s', flush=True)
    time.sleep(10)
    return None


APP = App('HandBrake', '1.9.0',
          'https://github.com/HandBrake/HandBrake/releases/download/1.9.0/HandBrake-1.9.0-x86_64-Win_GUI.zip',
          'HandBrake', [Test('install .NET 8', 'store install .NET Runtime 8', store='.NET Runtime 8', timeout=1200),
                        Test('install WPF', 'store install .NET Desktop Runtime 8', store='.NET Desktop Runtime 8',
                             timeout=1200),
                        Test('install from the App Store', 'store install HandBrake', store='HandBrake', timeout=1200),
                        Test('its files', rf'cmd.exe /c "dir /s /b C:\Programs\HandBrake"',
                             [r'HandBrake\\HandBrake\\HandBrake\.exe', r'HandBrake\\HandBrake\\hb\.dll']),
                        Test('four processors, as .NET sees it',
                             r'reg.exe add HKCU\Environment /v DOTNET_PROCESSOR_COUNT /t REG_SZ /d 4 /f',
                             [r'completed successfully']),
                        Test('encode a clip', rf'start {HANDBRAKE}\HandBrake.exe {A}\HandBrake\clip.mp4',
                             [r'\[UM\] Started HandBrake\.Worker\.exe'], timeout=420),
                        Test('the encoded video', r'cmd.exe /c "dir C:\Videos"', [r'(?i)clip\.m(p4|4v)']),
                        Test('its log', r'findstr.exe /s /c:"mux: track 0, [1-9]" C:\AppData\Roaming\HandBrake\logs\*.txt',
                             [r'mux: track 0, [1-9]'])],
          unpack=unpack, store='HandBrake', gui=True, interact=encode,
          runtimes=['.NET Runtime 8', '.NET Desktop Runtime 8'], dump='HandBrake.Worker.exe')
