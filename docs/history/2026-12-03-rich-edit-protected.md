## Protected text in Rich Edit

Third part of the Rich Edit window, after
[links](2026-12-03-rich-edit-links.md).  Programs mark parts of a rich
text box that the user should not change: the prompt in a console-like
log window, the fixed parts of a form letter or a template.  Delphi's
`TRichEdit` does it with `SelAttributes.Protected` and its
`OnProtectChange` event, which refuses the change unless the program
allows it.

- **`CFE_PROTECTED`** is a character effect like the others:
  `EM_SETCHARFORMAT` and `EM_GETCHARFORMAT` carry it, the Text Object
  Model's `ITextFont::GetProtected` and `SetProtected` read and set it, and
  RTF's `\protect` is read and written.
- **`EN_PROTECTED`**: when the event mask has `ENM_PROTECTED`, one of the
  user's edits (typing, Backspace and Delete, cut, paste, clear, and
  `EM_REPLACESEL`) that would change protected text, or type inside it, is
  first sent to the host as `EN_PROTECTED` (`ENPROTECTED`: the message and
  the range it would change).  A nonzero answer keeps the edit from
  happening; zero lets it go ahead.  The program's own `WM_SETTEXT`,
  `EM_STREAMIN` and Text Object Model edits are not asked about, as in
  Windows' Rich Edit.

`setuptest` (core self-tests, 64- and 32-bit) reads `\protect` text,
finds `CFE_PROTECTED` on it, gets `EN_PROTECTED` for a key typed inside
it and for `EM_REPLACESEL` over it with the range and message, and checks
that the parent's nonzero answer refuses both, that typing beside it asks
nothing, and that an answer of zero lets the change through.

[Tables' rows](2026-12-03-rich-edit-table-rows.md) came next.
