# ffmpeg (Gyan's static GPL build, MinGW with winpthreads) (tools/appcorpus.py):
# makes an H.264 and AAC MP4 from its test sources (30 s of SMPTE colour
# bars at 10 frames a second with a 440 Hz tone, encoded with the fastest
# preset, AAC sound being MP4's default; VLC plays it later, 870-vlc.py),
# converts it to VP9 and Opus in WebM, and ffprobe reads the result back.
# The App Store's button installs it: its zip unpacks into
# C:\Programs\FFmpeg\ffmpeg-7.1.1-essentials_build.  The Terminal takes
# command lines of at most 158 characters, so the commands run in its bin
# folder and stay under that.
DOC = 'ffmpeg (the App Store installs it; an MP4 converted to WebM)'
F = r'C:\Programs\FFmpeg\ffmpeg-7.1.1-essentials_build\bin'
APP = App('ffmpeg', '7.1.1',
          'https://github.com/GyanD/codexffmpeg/releases/download/7.1.1/ffmpeg-7.1.1-essentials_build.zip',
          'ffmpeg', [Test('install from the App Store', 'store install FFmpeg', store='FFmpeg', timeout=900),
                     Test('its bin folder', rf'cd {F}', builtin=True),
                     Test('ffmpeg -version', rf'ffmpeg.exe -hide_banner -version', [r'ffmpeg version 7\.1\.1']),
                     Test('ffmpeg make mp4', rf'ffmpeg.exe -v error -f lavfi -i smptebars=d=30:s=320x240:r=10 '
                          rf'-f lavfi -i sine=f=440:d=30 -c:v libx264 -preset ultrafast {A}\in.mp4', [],
                          timeout=900),
                     Test('ffmpeg mp4 to webm', rf'ffmpeg.exe -v error -i {A}\in.mp4 {A}\out.webm', [], timeout=900),
                     Test('ffprobe webm', rf'ffprobe.exe -v error -show_entries stream=codec_name -of csv=p=0 '
                          rf'{A}\out.webm', [r'vp9', r'opus']),
                     Test('back to Documents', r'cd C:\Documents', builtin=True)],
          store='FFmpeg')
