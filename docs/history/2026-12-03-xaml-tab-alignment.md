## XAML tab alignment

Thirteenth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after tab stops
([twelfth part](2026-12-03-xaml-tab-stops.md)).  A `RichEditBox`
paragraph's centred, right and decimal tab stops now place the text
after them as Word and WordPad do, where before every stop laid out as a
left one.

- **Placed** (`userland/textserv/textserv.c`): the text from a tab to
  the next tab or the paragraph's end is centred on a centred stop, ends
  at a right one, and has its first `.` at a decimal one (ending there
  when it has none); it never starts left of where the tab does.  The
  caret, clicks, word wrap and both drawing paths follow, and a line
  measured in pieces agrees with one measured whole.
- **Kept as before**: a bar stop lays out as a left one, and a stop's
  leader is kept and read back but not drawn.

`textservtest` finds text ending at a right stop, a number's decimal
point at a decimal stop, a word centred on a centred stop, the right
stop's text drawn there by pixels, and `EM_GETPARAFORMAT` keeping the
alignments.  Left for later parts: WinUI's text command bar flyout,
lists, RTF, links and the touch keyboard's input scope (bars and leaders
came in the [fourteenth part](2026-12-03-xaml-tab-leaders.md)).
