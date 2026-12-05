## XAML tab stops

Twelfth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after highlighted text
([eleventh part](2026-12-03-xaml-text-highlight.md)).  A tab in a XAML
text box now goes to a tab stop instead of being as wide as a space:
every half inch by default, or at a `RichEditBox` paragraph's own stops
(`ParagraphFormat.AddTab` on its `Document`, or Rich Edit's own
`PARAFORMAT` messages), with `Document.DefaultTabStop` setting the
interval past them.

- **Kept per paragraph** (`userland/textserv/runs.c`): a paragraph's
  stops sit on its mark with its alignment and indents, so Enter keeps
  them on both sides and undo and redo carry them; a paragraph without
  its own takes the default's, the host's or `SPF_SETDEFAULT`'s.
- **Laid out** (`textserv.c`): each tab is widened to the next stop
  past it, counted from the text's left edge so an indent counts, and
  what follows moves with it; the caret, clicks, word wrap and both
  drawing paths use the same widths.  Every stop lays out as a left
  one for now; a centred, right, decimal or bar stop's alignment and a
  leader are kept and read back but not drawn.
- **Every way in**: `EM_SETPARAFORMAT` and `EM_GETPARAFORMAT` with
  `PFM_TABSTOPS` (undefined over paragraphs that differ), the Text
  Object Model's `ITextPara` (`AddTab`, `DeleteTab`, `ClearAllTabs`,
  `GetTab`, `GetTabCount`; duplicates and `IsEqual` carry them) and
  `ITextDocument.SetDefaultTabStop`, and
  `Microsoft.UI.Text.ITextParagraphFormat` (`AddTab`, `DeleteTab`,
  `ClearAllTabs`, `GetTab`, `TabCount`).

`textservtest` finds tabs at the default stops and at a paragraph's
own, drawn there by pixels, past the last stop at the next half inch,
from the left edge in an indented paragraph, undefined over paragraphs
that differ, kept by Enter, undone, too many refused, `ITextPara`'s
`AddTab`, `GetTab(tomTabNext)`, `DeleteTab` and `ClearAllTabs`, a
smaller `DefaultTabStop`, `ITextParagraphFormat`'s tabs, and plain
text's from `SPF_SETDEFAULT`.  Left for later parts: centred, right
and decimal stops and leaders drawn, WinUI's text command bar flyout,
lists, RTF, links and the touch keyboard's input scope (the alignments
came in the [thirteenth part](2026-12-03-xaml-tab-alignment.md)).
