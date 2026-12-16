## OBS Studio takes a typed scene name

OBS Studio's corpus test used to press Enter on the name the Add Scene
box offers ("Scene 2"), because a name typed into the box was lost in
October ([OBS Studio](2026-10-14-obs-studio.md)).  The test now types
"News" over the offered name, and the saved scene collection must list
the scene by that name.

A trace of user32's key messages for OBS's Qt 6 windows showed every
step of the way as on Windows: the Add Scene dialog active and holding
the focus; each key queued to it with Shift's state (left Shift and
Shift for the capital N); `TranslateMessage` making the character, and
Qt's own look for it (`PeekMessage` of `WM_CHAR` while it handles
`WM_KEYDOWN`) finding it; and Enter going to the dialog.  The keyboard
and focus fixes made since October for other programs cover OBS too, so
the typed name now holds and the open problem is gone from its row.
