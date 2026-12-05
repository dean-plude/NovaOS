## XAML raised or lowered text and character spacing

Eighteenth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after all caps and small caps
([seventeenth part](2026-12-03-xaml-caps.md)).  A `RichEditBox`'s
characters can now be raised or lowered off the baseline by any number
of points, and spread apart or drawn closer, the way a logo, a heading or
a chemical formula sometimes wants.

- **Kept per character** (`userland/textserv/runs.c`) as values, the way
  size is: `CHARFORMAT`'s `yOffset` under `CFM_OFFSET`, and a
  `CHARFORMAT2`'s `sSpacing` under `CFM_SPACING` (a plain `CHARFORMAT`
  has no room for it, so its mask leaves it out), both in twips,
  undefined in `EM_GETCHARFORMAT` over text that differs, with undo and
  typing taking them as any other format.
- **Raised or lowered** (`fmt_lift()`): offset text has a baseline of its
  own, as a superscript does, with the line made taller to hold it, in
  `TxDraw`, `TxDrawD2D`'s GDI passes and its DirectWrite path.
- **Spaced** (`fmt_gap()`): each character's advance grows by the
  spacing, or shrinks by a negative one (never past the character's own
  width), so the caret, clicks and line breaks follow it, and the GDI
  passes draw with those advances.
- **Reached from TOM and WinRT** (`tomfmt.c`, `winrtfmt.c`), in points:
  `ITextFont`'s `Get/SetPosition` and `Get/SetSpacing`, and
  `ITextCharacterFormat`'s `Position` and `Spacing`, which were stubs.

`textservtest` finds `EM_GETCHARFORMAT` giving them back, text 3 points
up drawn 4 pixels higher by pixels and 3 points down 4 pixels lower,
undo, 7.5 points of spacing placing the next character 10 pixels on with
the gap blank and that character drawn at its place, a negative spacing,
a `CHARFORMAT`'s `CFM_SPACING` left alone, and the TOM and Windows
Runtime properties.  Hidden text came in the
[nineteenth part](2026-12-03-xaml-hidden.md); left for later parts:
kerning, WinUI's text command bar flyout, RTF, links and the touch
keyboard's input scope.
