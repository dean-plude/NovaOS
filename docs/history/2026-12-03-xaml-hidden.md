## XAML hidden text

Nineteenth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after raised or lowered text and character
spacing ([eighteenth part](2026-12-03-xaml-position-spacing.md)).  A
`RichEditBox`'s characters can now be hidden: kept in the text, but
neither shown nor reached by the caret, the way a note to oneself or an
answer key sometimes is.

- **Kept per character** (`userland/textserv/runs.c`), as bold is:
  `CHARFORMAT`'s `CFE_HIDDEN` under `CFM_HIDDEN`, undefined in
  `EM_GETCHARFORMAT` over text that differs, with undo taking it as any
  other format.
- **Not shown** (`hidden()`): hidden characters are measured as nothing,
  so the text after them closes up, and are not drawn in `TxDraw`,
  `TxDrawD2D`'s GDI passes or its DirectWrite path.
- **The caret goes past it.** The left and right arrows step over hidden
  text and stop before it, so typing there takes the shown text's format;
  Delete there removes the next character shown and leaves the hidden
  text.
- **Kept in the text**: `WM_GETTEXT` and copying still give it;
  `EM_GETTEXTEX`'s `GT_NOHIDDENTEXT` leaves it out.
- **Reached from TOM and WinRT** (`tomfmt.c`, `winrtfmt.c`): `ITextFont`'s
  `Get/SetHidden` (with `tomToggle`) and `ITextCharacterFormat`'s
  `Hidden`, which was a stub.

`textservtest` finds `EM_GETCHARFORMAT` giving it back, the text after
hidden text placed straight after what comes before and nothing drawn
past it by pixels, `WM_GETTEXT` keeping it and `GT_NOHIDDENTEXT` leaving
it out, the arrows stepping over it, Delete and typing beside it, undo,
the TOM and Windows Runtime properties, and plain text showing it all.
Reading RTF came in the
[twentieth part](2026-12-03-xaml-rtf-read.md); left for later parts:
kerning, protected text, WinUI's text command bar flyout, links and the
touch keyboard's input scope.
