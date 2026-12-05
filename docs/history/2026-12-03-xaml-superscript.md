## XAML superscript and subscript

Sixteenth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after bulleted and numbered lists
([fifteenth part](2026-12-03-xaml-lists.md)).  A `RichEditBox`'s
characters can now be superscript or subscript, as in x² or H₂O.

- **Kept per character** (`userland/textserv/runs.c`), as bold is:
  `CHARFORMAT`'s `CFE_SUPERSCRIPT` and `CFE_SUBSCRIPT` under
  `CFM_SUPERSCRIPT` (`CFM_SUBSCRIPT`), one turning the other off,
  undefined in `EM_GETCHARFORMAT` over text that differs, with undo and
  typing taking it as any other format.
- **Sized and placed**: such text is drawn in a font two thirds its size
  (its own font key), a superscript's baseline half its ascent above the
  line's so its top is about the text's beside it, a subscript's a third
  of its ascent below; a line makes room for both (`fmt_rise()`), and
  `TxDraw`, `TxDrawD2D`'s GDI passes and its DirectWrite path draw it
  there with its underline and strikethrough.
- **Reached from TOM and WinRT** (`tomfmt.c`, `winrtfmt.c`):
  `ITextFont`'s `Get/SetSuperscript` and `Get/SetSubscript` (with
  `tomToggle`), and `ITextCharacterFormat`'s `Superscript` and
  `Subscript`.

`textservtest` finds `EM_GETCHARFORMAT` giving it back and undefined
over text that differs, a superscript narrower than the text beside it
and drawn above the baseline by pixels, a subscript below it and turning
superscript off, undo, typing after it taking it, and the TOM and Windows
Runtime properties.  Left for later parts: `CharacterFormat.Position`
(`yOffset`), WinUI's text command bar flyout, RTF, links and the touch
keyboard's input scope (all caps and small caps came in the
[seventeenth part](2026-12-03-xaml-caps.md)).
