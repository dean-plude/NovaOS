## XAML text paragraph spacing

Tenth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after font sizes and faces
([ninth part](2026-11-21-xaml-text-font-sizes.md)).  Paragraphs in a
XAML `RichEditBox` can have space before and after them and their own
line spacing (`ParagraphFormat.SpaceBefore`, `SpaceAfter` and
`SetLineSpacing` on its `Document`, or Rich Edit's own messages), and a
`TextBox` takes them from its host's default paragraph format.

- **Kept with the indents** (`userland/textserv/runs.c`): a paragraph's
  format now holds seven values, its indents and its space before, space
  after, line spacing rule and line spacing, each either its own or the
  default's, on its paragraph mark as before.  The rule and its spacing
  are set together, as `PARAFORMAT2`'s are.
- **Spaced lines** (`textserv.c`): layout gives each line a pitch by its
  paragraph's rule (single, one and a half, double, at least and exactly
  so many points, a multiple of lines) and puts what the line gains
  above its text, the space before above a paragraph's first line and
  the space after below its last.  Mouse hits count a line's own space
  as its, scrolling shows the space above a line when the line still
  fits, and `TxGetNaturalSize` is the spaced height.
- **Every way in**: `EM_SETPARAFORMAT` and `EM_GETPARAFORMAT` with a
  `PARAFORMAT2` (`PFM_SPACEBEFORE`, `PFM_SPACEAFTER`, `PFM_LINESPACING`,
  undefined over paragraphs that differ), the host's `PARAFORMAT2` from
  `TxGetParaFormat` (XAML's `TextBoxView` answers one), the Text Object
  Model's `ITextPara` (`Get/SetSpaceBefore` and `Get/SetSpaceAfter` in
  points, `GetLineSpacing`, `GetLineSpacingRule`, `SetLineSpacing` with
  `tomLineSpacePercent` as a multiple; duplicates and `IsEqual` carry
  them), and `Microsoft.UI.Text.ITextParagraphFormat` (`SpaceBefore`,
  `SpaceAfter`, `LineSpacing`, `LineSpacingRule`, `SetLineSpacing`).

`textservtest` spaces after one paragraph and before the next and finds
the next one's top and the natural size follow, undefined over both,
undo, double, multiple, exactly and at-least line spacing placing the
lines, a rule past 5 refused, a space before drawn by pixels with the
caret following, `ITextPara`'s setters and getters with a duplicate's,
`ITextParagraphFormat.SetLineSpacing` and `SpaceAfter`, and plain text
spaced by the host's `PARAFORMAT2`.  Left for later parts: WinUI's text
command bar flyout (`TextCommandBarFlyout`, on `CommandBarFlyout` and
`CommandBar`), tabs and lists, RTF, links and the touch keyboard's input
scope.
