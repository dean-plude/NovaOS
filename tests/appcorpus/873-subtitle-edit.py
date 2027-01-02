# Subtitle Edit 4.0.16 (Nikolaj Olsson's subtitle editor, a .NET Framework
# 4.8 program: Windows Forms) installed the way a user gets it: one Get in
# the App Store, which installs what its listing requires first, Wine Mono,
# then Subtitle Edit's portable zip into C:\Programs\SubtitleEdit.  It first
# converts a SubRip file to WebVTT from the command line (its /convert
# switch), then opens the same file in its main window, which lists the
# subtitles and must match tests/reference/subtitle edit.png.  Windowed.
# (Its buttons' labels, "Play" and "Google it", are cut off at the
# baseline: Wine Mono draws them in the client area less 4 pixels on each
# side, 15 rows here, and Inter's cell at 11 pt is 19.)
import os, time

DOC = 'Subtitle Edit (a .NET Framework program on Wine Mono: converts and opens subtitles)'
SE = r'C:\Programs\SubtitleEdit'
SRC = r'C:\Programs\SubtitleEditTest'
DATA = r'C:\Apps\data'

SUBTITLES = ('1\n00:00:01,000 --> 00:00:04,000\nWelcome to NovaOS.\n\n'
             '2\n00:00:05,000 --> 00:00:08,500\nThese subtitles were\nconverted by Subtitle Edit.\n\n'
             '3\n00:00:10,000 --> 00:00:12,000\nThe end.\n')


def unpack(app, files, programs):
    """The subtitles in C:\\Programs\\SubtitleEditTest"""
    d = os.path.join(programs, 'SubtitleEditTest')
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, 'sample.srt'), 'w', newline='\r\n') as f:
        f.write(SUBTITLES)


def opened(nova, echo):
    """Starting a Windows Forms program on Wine Mono takes a while"""
    time.sleep(120)
    return None


APP = App('Subtitle Edit', '4.0.16', 'https://github.com/SubtitleEdit/subtitleedit/releases/download/4.0.16/SE4016.zip',
          'SubtitleEdit', [Test('install from the App Store', 'store install Subtitle Edit', store='Subtitle Edit', timeout=1800),
                           Test('its files', rf'cmd.exe /c "dir /b {SE}"', [r'SubtitleEdit\.exe', r'libse\.dll']),
                           Test('the subtitles', rf'cmd.exe /c "copy /y {SRC}\sample.srt {DATA}"', [r'1 file\(s\) copied']),
                           Test('convert to WebVTT', rf'{SE}\SubtitleEdit.exe /convert {DATA}\sample.srt WebVTT /outputfolder:{DATA}',
                                timeout=600),
                           Test('the WebVTT file', rf'cmd.exe /c "type {DATA}\sample.vtt"',
                                [r'WEBVTT', r'00:00:05\.000 --> 00:00:08\.500', r'converted by Subtitle Edit']),
                           Test('open the subtitles', rf'start {SE}\SubtitleEdit.exe {DATA}\sample.srt', timeout=120)],
          store='Subtitle Edit', gui=True, runtimes=['Wine Mono'], unpack=unpack, interact=opened)
