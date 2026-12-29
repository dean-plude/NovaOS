## Subtitle Edit in the App Store

Subtitle Edit, the subtitle editor, is a .NET Framework 4.8 Windows Forms
program, so it runs on Wine Mono; the App Store has it, and its Get
installs Wine Mono first. It worked with no change to NovaOS: the nightly
corpus converts a SubRip file to WebVTT with its `/convert` switch, checks
the WebVTT file, and opens the SubRip file in its main window, which lists
the three subtitles and shows the first for editing.
