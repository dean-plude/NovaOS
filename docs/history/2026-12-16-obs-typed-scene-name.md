## OBS Studio takes a typed scene name

OBS Studio's corpus test used to press Enter on the name the Add Scene
box offers ("Scene 2"), because a name typed into the box was lost in
October ([OBS Studio](2026-10-14-obs-studio.md)).  The test now types
"News" over the offered name, and the saved scene collection must list
the scene by that name.

The name was never lost in NovaOS.  A trace of user32's key messages for
OBS's Qt 6 windows showed every step as on Windows: the Add Scene dialog
active and holding the focus; each key queued to it with Shift's state;
`TranslateMessage` making the character, and Qt finding it with its own
`PeekMessage` of `WM_CHAR`; and Enter going to the dialog.  A second
trace, of the input-context calls Qt makes in imm32, showed Qt never
turning input on for the dialog: its keyboard focus was on a button, not
in the name box, so the letters went nowhere and Enter pressed OK.  OBS
30.2.3's dialog does not put the focus in its name box; OBS 31.1 added
that.  The test therefore presses Shift+Tab to step back from the OK
button into the box before typing, as a user would, and the typed name
is saved.  We could not check on Windows itself whether OBS 30.2.3
leaves the focus on OK there too, but Qt chooses the focused widget
itself, from window messages that NovaOS sends in Windows' order.
