# OBS Studio 30.2.3 (screen recording and live streaming, 64-bit, Qt 6)
# installed the way a user gets it: the App Store's download (the official
# zip, put in C:\Downloads) unpacked by the Store into C:\Programs\obs-studio.
# OBS draws with Direct3D 11, which NovaOS hands to DXVK on Mesa 3D's
# Vulkan (llvmpipe), so the App Store's Mesa 3D and DXVK are installed
# first, as a user without a GPU driver would.  OBS finds its data folder
# from the folder it runs in (../../data), so the Terminal goes there first,
# as the Store and the Start menu start it.  Its first start opens the
# Auto-Configuration Wizard over the main window; Esc cancels it.  The
# Scenes dock's + button then asks for a new scene's name.  OBS 30 leaves
# the focus on that dialog's OK button (31.1 puts it in the name box), so
# Shift+Tab goes back to the box, as a user would; "News", typed over the
# name it offers, goes under the default "Scene", and the main
# window (preview, docks, controls) must match
# tests/reference/obs studio.png.  Then Start Recording (Yes to its "No
# Sources" question: the empty canvas is recorded) and, half a minute later,
# Stop Recording: obs-ffmpeg-mux writes x264 video and AAC audio to an MKV
# in C:\Videos (the Videos folder of NovaOS's profile, C:\), which must be
# there and not tiny.  Alt+F4 closes OBS, which saves its scene collection:
# the file must hold the new scene by its typed name.  Nothing is captured
# or streamed (no network in the test).
# Windowed; it takes a few minutes to load its plugins without KVM.
import time

DOC = 'OBS Studio (Direct3D 11 through DXVK: adds a scene and saves it)'
OBS = r'C:\Programs\obs-studio\bin\64bit'
SCENES = r'C:\AppData\Roaming\obs-studio\basic\scenes\Untitled.json'
ADD_SCENE = (18, 710)       # the Scenes dock's + button (logical screen points)
RECORD = (987, 595)         # the Controls dock's Start/Stop Recording button
NO_SOURCES_YES = (686, 434) # Yes on its "No Sources" question


def add_scene(nova, echo):
    """Esc on the Auto-Configuration Wizard, then + in the Scenes dock, a
    name typed into its box and Enter; then about half a minute recorded"""
    time.sleep(240)                     # the main window and the wizard over it
    nova.keys('esc')
    time.sleep(40)
    nova.click(*ADD_SCENE)
    time.sleep(40)                      # the Add Scene dialog
    nova.keys('shift-tab')              # its OK button has the focus: back to the name box
    time.sleep(3)
    nova.qmp.type('News')
    time.sleep(10)
    nova.keys('ret')
    time.sleep(40)
    nova.click(236, 711)                # TEMP second look: the Sources dock's +
    time.sleep(20)
    nova.click(319, 426)                # (Display Capture)
    time.sleep(20)
    show_screen(nova, 'obs-create-source')
    nova.keys('ret')                    # (OK: a new source, its offered name)
    time.sleep(40)
    show_screen(nova, 'obs-source-properties')
    nova.keys('ret')                    # (OK on its properties)
    time.sleep(30)
    show_screen(nova, 'obs-with-source')
    nova.click(*RECORD)                 # Start Recording
    time.sleep(20)
    nova.click(*NO_SOURCES_YES)         # (Yes: record the canvas with no sources)
    time.sleep(30)
    nova.click(*RECORD)                 # Stop Recording
    time.sleep(30)                      # (the muxer finishes the file)
    return None


APP = App('OBS Studio', '30.2.3',
          'https://github.com/obsproject/obs-studio/releases/download/30.2.3/OBS-Studio-30.2.3-Windows.zip',
          'obs-studio', [Test('install Mesa 3D', 'store install Mesa 3D', store='Mesa 3D', timeout=1200),
                         Test('install DXVK', 'store install DXVK', store='DXVK', timeout=600),
                         Test('install from the App Store', 'store install OBS Studio', store='OBS Studio', timeout=1200),
                         Test('its folder', rf'cd {OBS}', builtin=True),
                         Test('add a scene', rf'start {OBS}\obs64.exe', timeout=400),
                         Test('saved scene', f'type {SCENES}', [r'"scene_order":\[\{"name":"Scene"\},\{"name":"News"\}\]'], builtin=True),
                         Test('recording', r'cmd.exe /c "dir C:\Videos"', [r'\s[1-9][\d,]{5,} \d{4}-\d\d-\d\d \d\d-\d\d-\d\d\.mkv', r'TEMP-fail-on-purpose'])],
          store='OBS Studio', gui=True, runtimes=['Mesa 3D', 'DXVK'], interact=add_scene)
