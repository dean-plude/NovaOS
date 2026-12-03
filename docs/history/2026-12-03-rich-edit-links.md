## Links in rich text

Second part of the Rich Edit window, after
[drawing it with the text services](2026-12-03-rich-edit-window.md).
Installers' licence pages, chat and log windows and help panes show web
addresses as links the user can click, either because the program turned
on automatic URL detection or because its RTF has a `HYPERLINK` field.

- **Automatic URL detection** (`EM_AUTOURLDETECT`, `EM_GETAUTOURLDETECT`):
  text that starts a word with `http://`, `https://`, `ftp://`, `mailto:`,
  `file:`, `news:`, `telnet:` or `www.` is a link up to the next space; a
  trailing full stop, comma, colon, semicolon, quote, `!` or `?` is left
  out, and so is a closing bracket the link did not open.  The links are
  found again whenever the text is laid out.
- **`HYPERLINK` fields**: the RTF reader keeps a field instruction's first
  word, and a `HYPERLINK` field's result is read with `CFE_LINK`, which
  `EM_SETCHARFORMAT` and `EM_GETCHARFORMAT` now carry too.
- **How a link looks and acts**: underlined in the link colour (the
  system's hot-track colour), the hand cursor over it, and `EN_LINK`
  (`ENLINK`: the mouse message and the link's character range) to the host
  for the mouse's messages and `WM_SETCURSOR` over it when the event mask
  has `ENM_LINK`.  A parent that answers nonzero keeps the message from the
  text, as Windows' Rich Edit does, so a click opens the link without
  moving the caret.

`setuptest` (core self-tests, 64- and 32-bit) finds a URL typed in a Rich
Edit window, its full stop left out, gets `EN_LINK` for a click on it and
none for a click beside it, checks that the parent's answer kept the click
from the text, reads a `HYPERLINK` field as a link, and finds the link
colour in what the window drew.  Opening a link is the program's: it calls
`ShellExecute` on the text in `EN_LINK`'s range.

[Protected text](2026-12-03-rich-edit-protected.md) came next.
