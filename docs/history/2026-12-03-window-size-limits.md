## Windows no bigger than the screen allows

A compatibility fix, after [own title bars](2026-12-03-own-title-bars.md):
egui's apps (the ArtCraft apps among them) ask `CreateWindowEx` for the
size they want, which on a 1280 x 800 screen is more than it has, and on
NovaOS got it, so their windows opened wider than the screen.  Windows
sizes such a window no bigger than a little more than the screen.

- **`WM_GETMINMAXINFO` is sent** (`userland/user32/win.c`'s
  `wnd_minmax`), with Windows' defaults filled in first (the screen to
  maximize to, `SM_CXMINTRACK` and `SM_CXMAXTRACK`, now defined), as the
  first message of a sizable or overlapped top-level window and whenever
  its size is checked.  It was never sent; `DefWindowProc` now leaves it
  as it comes, as on Windows.
- **Held to `ptMaxTrackSize`**: when such a window is made, and in
  `DefWindowProc`'s `WM_WINDOWPOSCHANGING` when `SetWindowPos` sizes it.
  Popups without a sizing border and child windows are made as asked, as
  on Windows.

`bigwintest`, a new core self-test, 64- and 32-bit, checks the message
and its defaults, an overlapped window asked for 4000 x 3000, a program's
own limit when made and when sized, `SWP_NOSIZE`, a program that answers
`WM_WINDOWPOSCHANGING` itself, popups and child windows, and
`SPI_GETWORKAREA`.  Not done: the desktop does not yet hold a window it
resizes by its border to the program's limits, and the ArtCraft apps are
left to the nightly corpus to recheck.
