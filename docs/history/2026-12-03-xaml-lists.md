## XAML bulleted and numbered lists

Fifteenth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after tab leaders and bar stops
([fourteenth part](2026-12-03-xaml-tab-leaders.md)).  A `RichEditBox`
paragraph can now be in a bulleted or numbered list, its marker drawn
before its text.

- **Kept per paragraph** (`userland/textserv/runs.c`), as its tab stops
  are: `PARAFORMAT`'s `wNumbering` (a bullet, arabic numbers, letters or
  roman numerals) and `PARAFORMAT2`'s start, style (`1)`, `(1)`, `1.`,
  `1`, no number, a new number) and tab, each set on its own, with the
  host's default and `SPF_SETDEFAULT` for plain text.  Enter keeps the
  list on both sides, and undo takes it back.
- **Numbered in turn** (`userland/textserv/textserv.c`): a list
  paragraph goes on from the one before when that is the same kind of
  list, unless it starts a new number; one with no number shows none
  and the next goes on from it.
- **Laid out and drawn**: each line of a list paragraph leaves room for
  the marker (the marker and a space, at least its `wNumberingTab`, or a
  quarter of an inch), tab stops counting from after it, and the first
  line's marker is drawn there by `TxDraw`, `TxDrawD2D`'s GDI passes and
  its DirectWrite path.
- **Reached from TOM and WinRT** (`tomfmt.c`, `winrtfmt.c`):
  `ITextPara`'s `Get/SetListType` (the style as `tomListPeriod` and the
  rest), `ListStart` and `ListTab`, and `ITextParagraphFormat`'s
  `ListType`, `ListStyle`, `ListStart` and `ListTab`.

`textservtest` finds each paragraph's text after its marker's room,
`EM_GETPARAFORMAT` giving the list back, the numbers I), II), III) drawn
in turn by pixels, a new number starting again and the next going on
from it, a paragraph with no number showing none, undo, the start,
bullets, Enter keeping the list, the TOM and Windows Runtime properties,
and plain text's default list.  Left for later parts: WinUI's text
command bar flyout, RTF, links and the touch keyboard's input scope
(superscript and subscript came in the [sixteenth part](2026-12-03-xaml-superscript.md)).
