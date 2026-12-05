## XAML tab leaders and bar stops

Fourteenth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after centred, right and decimal stops
([thirteenth part](2026-12-03-xaml-tab-alignment.md)).  A `RichEditBox`
paragraph's tab leaders and bar stops are now drawn, where before they
were kept and read back but not shown.

- **Leaders** (`userland/textserv/textserv.c`): a stop's dots, dashes,
  line, thick line or double line fill the gap its tab leaves before the
  text, a little in from both ends, the dots and dashes on a grid so
  they line up from one line to the next, in the text's colour and
  sized like its underline (`ITextPara.AddTab`'s `tomDots` and the
  rest, or `PARAFORMAT`'s leader bits).
- **Bar stops**: no tab goes to one any more; it is a line down every
  line of its paragraph at its position, as Word and WordPad draw it.
- **Everywhere text is drawn**: `TxDraw`, `TxDrawD2D`'s GDI passes and
  its DirectWrite path, and over a selection's highlight.

`textservtest` finds nothing drawn in a tab's gap without a leader, dots
across it with a dotted one, an unbroken line with a line leader,
`EM_GETPARAFORMAT` keeping the leader, and a tab passing a bar stop for
the next with the bar's line drawn there.  Left for later parts:
WinUI's text command bar flyout, RTF, links and the touch keyboard's
input scope (lists came in the [fifteenth part](2026-12-03-xaml-lists.md)).
