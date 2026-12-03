## Programs that draw their own title bar

A compatibility fix for programs that draw their own title bar: egui's
apps through winit (the ArtCraft apps among them), Chromium and Electron,
and SumatraPDF.  Such a program takes the title bar's place in
`WM_NCCALCSIZE`, draws its own title bar and buttons in its client area
and says in `WM_NCHITTEST` where they are; Windows then moves, resizes,
maximizes and closes the window from there.  On NovaOS the desktop drew
its own title bar above the program's, so EffectCraft, VectorCraft and the
ArtCraft Launcher showed two, and the program's own title bar and edges
did nothing.

- **The desktop draws no frame for them** (`userland/user32/win.c`): when
  a top-level window's `WM_NCCALCSIZE` puts its client area's top above
  where the desktop's title bar would end, user32 marks it as drawing its
  own (`WF_OWN_FRAME`) and tells the desktop with `CTL_SET_FRAME`'s new
  bit; the desktop (`kernel/wm`) then draws no title bar or border, still
  snaps and maximizes the window, and leaves its edges to the program.
  Giving the title bar back with `SWP_FRAMECHANGED` brings the desktop's
  back.  user32 draws none of its own frame over such a window either.
- **Moved and resized from the program's own title bar and edges**
  (`defwnd.c`): `DefWindowProc` now answers `WM_NCLBUTTONDOWN` on
  `HTCAPTION` with `SC_MOVE` and on the border codes with `SC_SIZE`, and
  those ask the desktop (`CTL_MOVESIZE`) to move or resize the window with
  the left button that is down, as Windows' own move loop does; the
  program gets the release afterwards.  winit's `drag_window`, which posts
  `WM_NCLBUTTONDOWN` with `HTCAPTION` from a client press, works the same
  way.  A double click on the title bar maximizes or restores, and
  `HTCLOSE`, `HTMINBUTTON` and `HTMAXBUTTON` close, minimize and maximize
  on the release, as on Windows.
- **Resize edges for those that keep a thin border** (SumatraPDF):
  `DefWindowProc`'s `WM_NCHITTEST` gives `HTLEFT` to `HTBOTTOMRIGHT` on
  the borders of a sizable window that draws its own title bar.

- **`SPI_GETWORKAREA` is the work area** (`misc.c`): the screen less the
  taskbar, as `GetMonitorInfo`'s `rcWork` already was, where it was the
  whole screen; a program that places or maximizes its own window by it
  no longer goes under the taskbar.

`frametest`, a new core self-test, checks both kinds of window without
the mouse (their frames, sizes and hit-tests, the desktop's title bar
coming back and going again) and then with the PS/2 mouse: dragging the
program's own title bar and left border, `drag_window`, a double click
that maximizes to the work area and restores, and the close button.  The
ArtCraft apps themselves are left to the nightly corpus to recheck.
