## XAML text highlight

Eleventh part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after paragraph spacing
([tenth part](2026-12-03-xaml-paragraph-spacing.md)).  Characters in a
XAML `RichEditBox` can be highlighted: a colour drawn behind them
(`CharacterFormat.BackgroundColor` on its `Document`, or Rich Edit's own
`CHARFORMAT2` messages), and a `TextBox`'s default character format can
carry one too.

- **One more property of a format** (`userland/textserv/runs.c`): a
  character's format can set a highlight or none (`CFM_BACKCOLOR`,
  `CFE_AUTOBACKCOLOR`), as it sets its colour; text typed after
  highlighted text is highlighted, and undo and redo carry it.  Only a
  `CHARFORMAT2` has one, so a plain `CHARFORMAT`'s flag is not read.
- **Drawn behind the text** (`textserv.c`, `dwtext.c`): each run with a
  highlight is filled the line's height before its text is drawn over
  it, in `TxDraw`, in `TxDrawD2D`'s passes and in the DirectWrite path
  XAML's text boxes use.  The selection's own highlight still goes over
  it.
- **Every way in**: `EM_SETCHARFORMAT` and `EM_GETCHARFORMAT` with a
  `CHARFORMAT2` (undefined over text that differs, the default's with
  `SCF_DEFAULT`), the Text Object Model's `ITextFont`
  (`Get/SetBackColor`, `tomAutoColor` for none; duplicates and `IsEqual`
  carry it) and `Microsoft.UI.Text.ITextCharacterFormat`
  (`BackgroundColor`, transparent for none).

`textservtest` highlights a word and finds it drawn on yellow the line's
height with its text over it, read back, undefined over plain and
highlighted text, a `CHARFORMAT`'s flag left alone, undo and redo,
typing taking it, `ITextFont`'s `SetBackColor` and `GetBackColor`,
`ITextCharacterFormat.BackgroundColor` set and cleared, plain text
highlighted by `SCF_DEFAULT`, and `TxDrawD2D` drawing it on a
transparent background.  Left for later parts: WinUI's text command bar
flyout, tabs and lists, RTF, links and the touch keyboard's input scope.
