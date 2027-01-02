program: **Subtitle Edit 4.0.16** (App Store; .NET Framework, Windows Forms, on Wine Mono)
kind: program
rating: Silver
works: Installs from the App Store, whose Get installs Wine Mono first; converts a SubRip file to WebVTT from the command line (`/convert`), and opens a SubRip file in its main window, which lists the subtitles with their times and shows the first one for editing ([history](history/2026-12-29-subtitle-edit.md))
problems: The lowest pixels of some button labels are cut off (the "y" in "Play"): Wine Mono draws a button's label in its client area less 4 pixels on each side, and NovaOS's Inter is taller than the 11-point Microsoft Sans Serif that Wine Mono asks for; its video player, waveform, spell check and online translation not checked yet
checked: nightly corpus ([`873-subtitle-edit.py`](../tests/appcorpus/873-subtitle-edit.py))
