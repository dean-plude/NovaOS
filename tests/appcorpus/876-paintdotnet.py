# Paint.NET 5.1 (dotPDN's image editor, 64-bit, Windows Forms on .NET 9
# drawing with Direct2D) installed the way a user gets it: the App Store's
# portable zip, which carries its own .NET 9 (self-contained), unpacked into
# C:\Programs\Paint.NET.  It starts with a new, empty image, and its window
# must match tests/reference/paintdotnet.png.  Windowed.
import time

DOC = 'Paint.NET (Windows Forms on .NET 9 with Direct2D: starts with a new image)'
PDN = r'C:\Programs\Paint.NET'
CRASH_LOG = PDN + r'\Paint.NET App Files\CrashLogs\pdncrash.1.log'    # (where it writes what stopped it)


def shown(nova, echo):
    """.NET 9 starting, then Paint.NET's canvas, toolbars and tool windows"""
    time.sleep(90)
    show_screen(nova, 'paintdotnet-starting.png')
    time.sleep(90)
    return None


APP = App('Paint.NET', '5.1.12',
          'https://github.com/paintdotnet/release/releases/download/v5.1.12/paint.net.5.1.12.portable.x64.zip',
          'Paint.NET', [Test('install from the App Store', 'store install Paint.NET', store='Paint.NET', timeout=1800),
                        Test('its files', rf'cmd.exe /c "dir /b {PDN}"', [r'paintdotnet\.exe', r'PaintDotNet\.Core\.dll']),
                        Test('start it', rf'start {PDN}\paintdotnet.exe', timeout=120)],
          store='Paint.NET', gui=True, interact=shown, logs=[CRASH_LOG])
