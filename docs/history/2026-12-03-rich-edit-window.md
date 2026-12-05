## The Rich Edit window drawn by the text services

Compatibility work for programs that show rich text in a window:
installers' licence pages (Inno Setup, NSIS), WordPad-like editors, chat
and log windows, and .NET's and Delphi's rich text boxes, which are
`msftedit.dll`'s `RICHEDIT50W` and `riched20.dll`'s `RichEdit20W` and
`RichEdit20A`.  Until now those classes were the edit control with RTF
turned into plain text on the way in: one font, no bold, no colours, no
lists or tab stops.  The text services behind XAML's text boxes
([RTF read](2026-12-03-xaml-rtf-read.md), [written](2026-12-03-xaml-rtf-write.md))
already hold all of that, so the window is now a text host over them, as
Windows' is.

- **The window** (`userland/riched20/riched20.c`, built again as
  `msftedit.dll`): an `ITextHost2` over `CreateTextServices`.  It gives the
  text services the window's client area, caret, capture, focus, timers
  and device context, draws them in `WM_PAINT` (into the DC that comes in
  `wParam` when there is one, as VCL's double buffering hands it), and
  passes their notifications on: `EN_CHANGE`, `EN_UPDATE`, `EN_MAXTEXT`,
  `EN_VSCROLL` and the focus codes as `WM_COMMAND`, `EN_SELCHANGE`,
  `EN_MSGFILTER` and `EN_REQUESTRESIZE` as `WM_NOTIFY`.  `WM_SETFONT`'s
  font is the default character format; the style gives the property bits
  (multiline, read-only, password, word wrap unless it scrolls sideways,
  `ES_NOHIDESEL`, `ES_SAVESEL`); `EM_SETBKGNDCOLOR`, `EM_SETMARGINS`,
  `EM_GETLINE` and, in a `RichEdit20A` window, ANSI text ranges are the
  window's own.
- **Scroll bars**: the window's bars show where the text services' view
  is, and show only while the text needs them, unless the style has
  `ES_DISABLENOSCROLL`.
- **Scrolling in the text services** (`userland/textserv/textserv.c`):
  `WM_VSCROLL` and `WM_HSCROLL`, the mouse wheel (the system's lines per
  notch), Page Up and Page Down, `EM_LINESCROLL`, `EM_SCROLL`,
  `EM_SCROLLCARET`, `EM_GETFIRSTVISIBLELINE`, `EM_GETSCROLLPOS` and
  `EM_SETSCROLLPOS`, with `EN_VSCROLL` and `EN_HSCROLL` under
  `ENM_SCROLL`; and `TxGetVScroll` and `TxGetHScroll` for a host's bars.
- **Find** in the text services: `EM_FINDTEXT`, `EM_FINDTEXTEX` and their
  `W` forms, forwards and backwards, matching case or not, whole words.

`setuptest` (core self-tests, 64- and 32-bit) keeps its checks of RTF in
and out of the three classes, and adds a Rich Edit window in a visible
parent: the font `WM_SETFONT` gave it, its scroll bar shown for sixty
lines and hidden for one, `EM_SETSCROLLPOS` and `WM_VSCROLL` moving the
view and the bar with it, its text drawn into `WM_PAINT`'s DC, typing,
`EN_CHANGE` and `EN_SELCHANGE` reaching the parent, and `EM_SETREADONLY`.
Printing (`EM_FORMATRANGE`), zoom and embedded objects are not in yet;
links came [next](2026-12-03-rich-edit-links.md).
