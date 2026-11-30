# Settings Sound viewport

Settings Sound shares its device-row, slider, and empty-list drawing with a pure GDI painter. The native input adapter keeps the original slider hit area and uses the live audio device identifiers for volume and default-device changes.

The 2,448-byte full-page snapshot contains the current navigation and scroll layout and up to eight device rows each for output and input, including rows revealed by scrolling. Each row carries its displayed name, native fixed-point volume, default indicator, and muted indicator. The audio device signatures and identifiers stay in the kernel.

The opt-in scene broker uses operation 66 and a full-frame lease for the current window, session and generation. Before presenting, it compares the staged viewport and private endpoint signature against a fresh kernel sample. Only successful presentation commits the signature, navigation geometry, and scroll state.

`python3 tests/tools/wm_settings_display.py` accepts `--page Sound` with `legacy`, `ring3`, and `compare`. The replay uses an HD Audio input and output with a silent host backend. It checks the System → Sound → System transition with the presenter active, then compares client and desktop pixels outside the clock and changing System readings.
