## XAML rich text written as RTF

Twenty-first part of XAML text input, item 1 of 0.2.3 "Nebula"
([plan](releases/0.2.3.md)), after reading RTF
([twentieth part](2026-12-03-xaml-rtf-read.md)).  A `RichEditBox` now
gives its text back as Rich Text Format too, the way a program saves a
document or hands formatted text on, so what it read comes out again with
its formats.

- **An RTF writer** (`rtf_write()` in `userland/textserv/rtf.c`): a font
  table of the faces the text uses (the default's first, `\deff0`), a
  colour table of its colours and highlights, each run's character format
  in full after `\plain` (face, size, bold, italic, underline,
  strikethrough, hidden, all and small caps, superscript and subscript,
  colour, highlight, raised or lowered, spacing), and each paragraph's
  format after `\pard` (alignment, indents, spacing before and after, line
  spacing, tab stops with their alignment and leaders, `\pn` lists).
  Characters past ASCII are `\uN` with `?` after them; braces and
  backslashes are escaped.  A paragraph mark's own format, which holds its
  paragraph's, starts no new run.
- **How it goes out**: `EM_STREAMOUT` with `SF_RTF`, or `SF_TEXT` (each
  paragraph mark as CR LF, in the ANSI code page, `SF_USECODEPAGE`'s or
  as UTF-16 with `SF_UNICODE`), all the text or `SFF_SELECTION`'s, handed
  to the callback in pieces until all is taken, a callback's error kept in
  `dwError`; and a Windows Runtime document's or range's `GetText` with
  `TextGetOptions.FormatRtf`.

`textservtest` writes the WordPad-like document of the twentieth part
five bytes at a time and finds its font and colour tables, formats,
paragraphs, tab stops and list in the RTF, reads it back to the same text
and formats and writes the same RTF again; it writes the selection,
`SF_TEXT` with CR LF, `SF_UNICODE`, a callback's error, `GetText` with
`FormatRtf` and a plain text box's text.  Left for later parts: `\ls`
lists, tables, kerning, protected text, links and the touch keyboard's
input scope.
