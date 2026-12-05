## Tables in RTF line up

Fourth part of the Rich Edit window, after
[protected text](2026-12-03-rich-edit-protected.md).  Licence agreements
and readme files written in Word often have a table: a list of
components and their licences, or of files and versions.  The RTF reader
made each cell a tab and each row a paragraph, so a table's columns
wandered with the default tab stops.

- **A row's tab stops**: the reader keeps the row's cell edges (`\cellx`)
  and the room inside them (`\trgaph`) from `\trowd`, and the paragraph a
  row makes (`\row`) gets a tab stop where each cell after the first
  starts, so every row's cells start in the same place.
- **No tab after the last cell**: the tab the last `\cell` made before
  `\row` is dropped, so the row's text ends with its last cell.
- **Nested tables** (`\nestcell`, `\nestrow`) read as cells and rows too.

This is not yet Rich Edit's own table: there are no borders, and a cell
wider than its column pushes the rest of the row along.  `setuptest`
(core self-tests, 64- and 32-bit) reads a two-row table and checks the
first row's text and the second row's tab stops.
