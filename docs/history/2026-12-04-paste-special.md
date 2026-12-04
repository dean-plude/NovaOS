## The Paste Special dialog

Edit > Paste Special lets the user pick the form pasted data takes (a
spreadsheet as an object, as a picture, as plain text) or paste a link to
it instead.  Programs show it with oledlg's `OleUIPasteSpecial`, which on
NovaOS answered as if the user had pressed Cancel.

- **Paste** lists the formats the program offers (its paste entries)
  that the copied data has; **Paste Link** lists the entries marked for a
  link type the data has.  An entry's name and result text take the
  copied object's type name in place of `%s`, from the data's Object
  Descriptor, which also gives the Source line.
- **OK** hands back the chosen entry's index, whether it is a link, and
  `PSF_SELECTPASTE` or `PSF_SELECTPASTELINK`.  With no data object given
  the dialog reads the clipboard (`OleGetClipboard`) and hands that data
  object back for the program to release.
- The caption, `PSF_SELECTPASTELINK` to start on Paste Link, Help and the
  hook work as in the Insert Object dialog, and `OleUIPasteSpecialA`
  converts the ANSI entries.
- **Not here yet:** Display As Icon (shown disabled), excluded classes,
  and refreshing the list when the clipboard changes while the dialog is
  open.

`oledlgtest` (core self-tests, 64- and 32-bit) checks it over a data
object of its own and over the clipboard's.
