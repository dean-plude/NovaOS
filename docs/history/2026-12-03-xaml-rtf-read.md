## XAML rich text read from RTF

Twentieth part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after hidden text
([nineteenth part](2026-12-03-xaml-hidden.md)).  A `RichEditBox` can now
be given Rich Text Format, the way programs load a saved document, paste
from WordPad or fill a box with formatted text: the text comes in with its
fonts, sizes, colours, paragraph formats, tab stops and lists.

- **An RTF reader** (`userland/textserv/rtf.c`): groups with their own
  character and paragraph formats, the font table (each font's code page
  from its `\fcharset`) and colour table, `\ansicpg` and `\'hh` bytes
  through `MultiByteToWideChar`, `\u` with `\uc`'s fallback skipped,
  special characters (`\tab`, `\emdash`, quotes, `\~` and the like),
  `\bin`, and unknown `\*` destinations, pictures, objects, headers,
  footers, footnotes, fields' instructions and style sheets left out.
- **Character formats**: `\b`, `\i`, `\ul` and its kinds, `\strike`,
  `\v`, `\caps`, `\scaps`, `\super`, `\sub`, `\up`, `\dn`, `\expndtw`,
  `\fs`, `\f`, `\cf`, `\highlight`/`\cb`/`\chcbpat` and `\plain`.
- **Paragraph formats**: `\ql`/`\qr`/`\qc`/`\qj`, `\li`, `\fi`, `\ri`,
  `\sb`, `\sa`, `\sl` with `\slmult`, tab stops (`\tx`, `\tb`, centred,
  right and decimal, with leaders), and `\pn` lists (bullets, numbers,
  letters and Roman numerals, their start and their text after);
  `\pard` gives back the default, and the formats after the last `\par`
  go to the final paragraph.
- **How it comes in**: `EM_STREAMIN` with `SF_RTF` (and `SF_TEXT`,
  `SF_UNICODE`, `SF_USECODEPAGE`, `SFF_SELECTION`), the callback asked
  for pieces until it gives none and its error kept in `dwError`;
  `WM_SETTEXT` and `EM_SETTEXTEX` given text that starts `{\rtf`; and a
  Windows Runtime document's or range's `SetText` with
  `TextSetOptions.FormatRtf`.  The whole text replaced clears undo and
  puts the caret at the start; a selection replaced is one undo step.
  Plain text boxes take RTF's text without its formats.

`textservtest` streams a WordPad-like document seven bytes at a time and
finds its text (an accented character from its code page, a `\u`
character, escaped braces, a tab, a skipped picture), the faces, sizes,
bold, italic, underline, colours, highlight, superscript, strikethrough
and hidden text where they were, a centred and indented paragraph with
its spacing, tab stops, a numbered list starting at 3, and the final
paragraph's format; a selection replaced and undone, `SF_TEXT` keeping
RTF as text, `SF_UNICODE`, a callback's error, `WM_SETTEXT`,
`EM_SETTEXTEX` with a code page and a selection, `FormatRtf`, and plain
text.  Writing RTF came in the
[twenty-first part](2026-12-03-xaml-rtf-write.md); left for later parts:
`\ls` lists, tables, kerning, protected text, links and the touch
keyboard's input scope.
